/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * ghostvr_jitmap.dll, part six: what a slow game's threads are doing (743: Time Crisis' Quest port at 40 to 70 frames
 * of 90, "guest running" in Venture's log and nothing about what it ran).
 *
 * Venture has the answer built in (core/hot_spots.cpp, its "[hot]" lines and the "[...]" part of "[frame-path]"): it
 * looks at the four busiest threads 100 times a second. Which are busy it learns from GetThreadTimes, and Wine has no
 * thread times on a PS5 (session.log "get_thread_times not implemented on this platform") nor on a Mac: every thread
 * reads 0, so none is ever looked at, and no report has a "[hot]" line. Here GetThreadTimes answers from the looks
 * themselves: a thread found waiting in the kernel wasn't running, one found anywhere else was.
 *
 * A look stops the thread for a moment, so a game that holds its rate is never looked at: Venture's "Frames submitted"
 * line opens a window of LOOK_SECONDS when the rate is under 85% of the headset's, once a minute and rarer later. After
 * a window our own lines give the split by library, for a player who quits before Venture's minute is up.
 *
 * While Venture holds a thread stopped, hook_GetThreadContext runs: nothing there may take a lock or memory, the
 * stopped thread could be holding it. It leaves the address in two TLS slots, and hook_GetThreadTimes, which Venture
 * calls once the thread runs again, does the rest. Same for look() here. */
#include <windows.h>
#include <string.h>

void venture_log(const char *text);
void log_line(const char *text);
int jitmap_in_pool(const void *p);

#define LOOK_SECONDS 6
#define WATCHED 256
#define PLACES 24
#define TICKS_MS 10000                     /* FILETIME's 100 ns, a millisecond */
#define LOOK_TICKS (10 * TICKS_MS)         /* what one look stands for: Venture looks every 10 ms */

enum kind { TRANSLATED, MODULE, CALL, WAIT, GENERATED, UNIX };
struct place { ULONG_PTR at; unsigned n; enum kind kind; };
struct watched {
    HANDLE h;                              /* the handle Venture keeps for this thread */
    DWORD tid;
    LONG64 ran, rank;                      /* the times GetThreadTimes gives: after a look, and when Venture chooses */
    ULONGLONG looked, ranked;              /* GetTickCount64 of the last look, and of rank's last step */
    unsigned share;                        /* of 1000 looks, how many found it running, the newest counting most */
    unsigned looks, work;                  /* this window */
    struct place places[PLACES];
};

BOOL (WINAPI *real_GetThreadTimes)(HANDLE, LPFILETIME, LPFILETIME, LPFILETIME, LPFILETIME);
BOOL (WINAPI *real_GetThreadContext)(HANDLE, LPCONTEXT);

static struct watched watched[WATCHED];
static SRWLOCK guard = SRWLOCK_INIT;
static DWORD slot_thread = TLS_OUT_OF_INDEXES, slot_ip = TLS_OUT_OF_INDEXES;
static volatile LONG wine_has_times;
static volatile LONG open;                 /* a window is open */
static ULONGLONG open_until, open_next;
static unsigned windows, rate_got, rate_want;   /* the rates are frames a second times 100 */
static DWORD sender;                       /* the thread that hands the frames over */

static struct watched *by_handle(HANDLE h)
{
    unsigned i;
    for (i = 0; i < WATCHED; i++) if (watched[i].h == h) return &watched[i];
    return NULL;
}

/* An address in one of ntdll's system call stubs (mov r10,rcx; mov eax,<number>; ...; syscall; ret), where Wine says a
 * thread inside the call stands: the stub's start */
static ULONG_PTR stub_of(ULONG_PTR ip, ULONG_PTR ntdll)
{
    static const BYTE start[] = { 0x4c, 0x8b, 0xd1, 0xb8 };
    ULONG_PTR at;
    for (at = ip; at > ip - 40 && at > ntdll + 0x1000; at--) if (!memcmp((const void *)at, start, sizeof(start))) return at;
    return 0;
}

static int is_wait(ULONG_PTR stub, HMODULE ntdll)
{
    static const char *const names[] = { "NtWaitForSingleObject", "NtWaitForMultipleObjects", "NtDelayExecution",
        "NtWaitForAlertByThreadId", "NtSignalAndWaitForSingleObject", "NtRemoveIoCompletion", "NtRemoveIoCompletionEx",
        "NtWaitForWorkViaWorkerFactory", "NtWaitForKeyedEvent" };
    static ULONG_PTR waits[sizeof(names) / sizeof(*names)];
    static volatile LONG known;
    unsigned i;
    if (!known) {
        for (i = 0; i < sizeof(names) / sizeof(*names); i++) waits[i] = (ULONG_PTR)GetProcAddress(ntdll, names[i]);
        InterlockedExchange(&known, 1);
    }
    for (i = 0; i < sizeof(names) / sizeof(*names); i++) if (waits[i] == stub) return 1;
    return 0;
}

/* Where a thread stood. Never with guard held (the loader's lock is taken), never while the thread is stopped. */
static struct place classify(ULONG_PTR ip)
{
    static HMODULE ntdll;
    struct place p = { 0, 1, UNIX };
    MEMORY_BASIC_INFORMATION info;
    HMODULE module = NULL;
    ULONG_PTR stub;

    if (jitmap_in_pool((const void *)ip)) { p.kind = TRANSLATED; return p; }
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCSTR)ip, &module) || !module) {
        /* memory Windows programs know is code somebody made (Java's compiler); what Wine calls free is its own side */
        if (VirtualQuery((const void *)ip, &info, sizeof(info)) && info.State == MEM_COMMIT) p.kind = GENERATED;
        return p;
    }
    if (!ntdll) ntdll = GetModuleHandleA("ntdll.dll");
    if (module == ntdll && (stub = stub_of(ip, (ULONG_PTR)ntdll))) {
        p.at = stub;
        p.kind = is_wait(stub, ntdll) ? WAIT : CALL;
        return p;
    }
    p.at = (ULONG_PTR)module;
    p.kind = MODULE;
    return p;
}

/* guard held */
static void note(struct watched *w, struct place p, int often)
{
    int running = p.kind != WAIT;
    unsigned i;

    w->looked = GetTickCount64();
    w->share = often ? (w->share * 63 + (running ? 1000 : 0)) / 64 : (w->share * 7 + (running ? 1000 : 0)) / 8;
    if (!open || !often) return;
    w->looks++;
    w->work += running;
    for (i = 0; i < PLACES; i++) {
        if (!w->places[i].n) { w->places[i] = p; return; }
        if (w->places[i].kind == p.kind && w->places[i].at == p.at) { w->places[i].n++; return; }
    }
}

/* One look costs the thread the time it stands still, and that isn't the same everywhere: ours are timed, for the log,
 * and to leave a console alone where they take too long (Venture's own looks do the same three calls). */
#ifndef LOOK_TOO_LONG                      /* tests/quest sets it: 1 to see it act, high for a busy Mac */
#define LOOK_TOO_LONG 500                  /* microseconds: a twentieth of the thread's time at 100 looks a second */
#endif
static volatile LONG64 stopped_ticks;
static volatile LONG stopped_times, stopped_long;      /* looks, and those over LOOK_TOO_LONG */

static unsigned stopped_us(void)
{
    LARGE_INTEGER hz;
    LONG times = stopped_times;
    if (!times || !QueryPerformanceFrequency(&hz)) return 0;
    return (unsigned)(stopped_ticks * 1000000 / hz.QuadPart / times);
}

static int look(HANDLE h, ULONG_PTR *ip)
{
    LARGE_INTEGER from, to, hz;
    CONTEXT c;
    BOOL ok;
    c.ContextFlags = CONTEXT_CONTROL;
    QueryPerformanceCounter(&from);
    if (SuspendThread(h) == (DWORD)-1) return 0;
    ok = GetThreadContext(h, &c);
    ResumeThread(h);
    QueryPerformanceCounter(&to);
    QueryPerformanceFrequency(&hz);
    InterlockedExchangeAdd64(&stopped_ticks, to.QuadPart - from.QuadPart);
    if ((to.QuadPart - from.QuadPart) * 1000000 / hz.QuadPart > LOOK_TOO_LONG) InterlockedIncrement(&stopped_long);
    InterlockedIncrement(&stopped_times);
    if (ok) *ip = c.Rip;
    return ok;
}

static void add(char *line, int size, const char *text)
{
    int have = lstrlenA(line);
    if (have < size - 1) lstrcpynA(line + have, text, size - have);
}

static void name_of(struct place p, char *out)     /* out: 80 bytes */
{
    if (p.kind == TRANSLATED) { lstrcpyA(out, "the game's own code (translated)"); return; }
    if (p.kind == GENERATED) { lstrcpyA(out, "other generated code (Java)"); return; }
    if (p.kind == UNIX) { lstrcpyA(out, "Wine's Unix side"); return; }
    if (p.kind == MODULE) {
        char path[MAX_PATH], *at, *base = path;
        DWORD n = GetModuleFileNameA((HMODULE)p.at, path, sizeof(path));
        if (!n || n >= sizeof(path)) { lstrcpyA(out, "?"); return; }
        for (at = path; *at; at++) if (*at == '\\' || *at == '/') base = at + 1;
        lstrcpynA(out, base, 80);
        return;
    }
    {
        const BYTE *base = (const BYTE *)GetModuleHandleA("ntdll.dll");
        const IMAGE_NT_HEADERS64 *nt = (const IMAGE_NT_HEADERS64 *)(base + ((const IMAGE_DOS_HEADER *)base)->e_lfanew);
        const IMAGE_EXPORT_DIRECTORY *e = (const IMAGE_EXPORT_DIRECTORY *)
            (base + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress);
        const DWORD *names = (const DWORD *)(base + e->AddressOfNames), *functions = (const DWORD *)(base + e->AddressOfFunctions);
        const WORD *ordinals = (const WORD *)(base + e->AddressOfNameOrdinals);
        DWORD i;
        for (i = 0; i < e->NumberOfNames; i++)
            if ((ULONG_PTR)base + functions[ordinals[i]] == p.at) { lstrcpynA(out, (const char *)base + names[i], 80); return; }
        wsprintfA(out, "system call %u", *(const DWORD *)(p.at + 4));
    }
}

static void places(char *line, int size, const struct watched *w, int waits)
{
    char used[PLACES] = { 0 }, name[80], text[120];
    unsigned shown, i, best;
    for (shown = 0; shown < 8; shown++) {
        for (best = PLACES, i = 0; i < PLACES; i++)
            if (w->places[i].n && !used[i] && (w->places[i].kind == WAIT) == waits &&
                (best == PLACES || w->places[i].n > w->places[best].n)) best = i;
        if (best == PLACES || w->places[best].n * 200 < w->looks) break;    /* under half a percent */
        used[best] = 1;
        name_of(w->places[best], name);
        wsprintfA(text, "%s%s %u%%", shown ? ", " : "", name, (w->places[best].n * 100 + w->looks / 2) / w->looks);
        add(line, size, text);
    }
    if (!shown) add(line, size, "none");
}

/* The window's lines: the thread that hands the frames over, then the two busiest others */
static void report(void)
{
    static struct watched seen[WATCHED];           /* one report at a time: only the caller that closed the window */
    char line[1500], text[80];
    unsigned i, shown, best, got = rate_got, want = rate_want;
    DWORD frames = sender;

    AcquireSRWLockExclusive(&guard);
    CopyMemory(seen, watched, sizeof(seen));
    ReleaseSRWLockExclusive(&guard);
    for (shown = 0; shown < 3; shown++) {
        for (best = WATCHED, i = 0; i < WATCHED; i++)
            if (seen[i].h && seen[i].looks >= 20 && (seen[i].work || seen[i].tid == frames) &&
                (best == WATCHED || seen[i].tid == frames ||
                 (seen[best].tid != frames && seen[i].work > seen[best].work))) best = i;
        if (best == WATCHED) break;
        if (!shown) {
            wsprintfA(line, "jitmap: slow, %u.%u of %u frames a second: its busiest threads for %u s, a look every 10 ms that "
                      "stops a thread for %u us (a library's part has the time inside its calls, waits in the driver too)",
                      got / 100, got % 100 / 10, (want + 50) / 100, LOOK_SECONDS, stopped_us());
            venture_log(line);
        }
        wsprintfA(line, "jitmap: thread %lu%s at work in %u%% of %u looks: ", seen[best].tid,
                  seen[best].tid == frames ? " (hands the frames over)" : "",
                  (seen[best].work * 100 + seen[best].looks / 2) / seen[best].looks, seen[best].looks);
        places(line, sizeof(line), &seen[best], 0);
        wsprintfA(text, "; waiting: ");
        add(line, sizeof(line), text);
        places(line, sizeof(line), &seen[best], 1);
        venture_log(line);
        seen[best].h = NULL;
    }
}

static void close_when_over(void)
{
    if (open && GetTickCount64() >= open_until && InterlockedExchange(&open, 0)) report();
}

static LONG64 whole(const FILETIME *t) { return (LONG64)((ULONGLONG)t->dwHighDateTime << 32 | t->dwLowDateTime); }

BOOL WINAPI hook_GetThreadContext(HANDLE h, LPCONTEXT c)
{
    BOOL ok = real_GetThreadContext(h, c);
    if (ok && slot_ip != TLS_OUT_OF_INDEXES && (c->ContextFlags & CONTEXT_CONTROL) == CONTEXT_CONTROL) {
        TlsSetValue(slot_ip, (void *)c->Rip);      /* the thread is stopped: no lock, no memory */
        TlsSetValue(slot_thread, h);
    }
    return ok;
}

BOOL WINAPI hook_GetThreadTimes(HANDLE h, LPFILETIME created, LPFILETIME ended, LPFILETIME kernel, LPFILETIME user)
{
    BOOL ok = real_GetThreadTimes(h, created, ended, kernel, user), mine = FALSE, known, due = FALSE;
    DWORD me = GetCurrentThreadId(), tid = 0;
    ULONG_PTR ip = 0;
    struct place p;
    struct watched *w;
    LONG64 give = 0;
    ULONGLONG now;
    int sampled;

    if (!ok || wine_has_times || slot_ip == TLS_OUT_OF_INDEXES || h == GetCurrentThread()) return ok;
    if (whole(kernel) || whole(user)) {            /* a Wine that knows: nothing to add */
        InterlockedExchange(&wine_has_times, 1);
        return ok;
    }
    sampled = TlsGetValue(slot_thread) == h;
    if (sampled) {
        ip = (ULONG_PTR)TlsGetValue(slot_ip);
        TlsSetValue(slot_thread, NULL);
    } else {
        close_when_over();
    }
    now = GetTickCount64();
    AcquireSRWLockShared(&guard);
    if ((w = by_handle(h))) tid = w->tid, due = open && !sampled && now - w->looked >= 500;
    known = w != NULL;
    ReleaseSRWLockShared(&guard);
    if (!known) {
        /* Venture's sampler gets a thread's handle from the thread itself, which asks its times once: that one is
         * kept. Handles opened by others (its thread lists) come and go, and stay as Wine answers them. */
        if (GetThreadId(h) != me) return ok;
        AcquireSRWLockExclusive(&guard);
        if ((w = by_handle(NULL))) {
            ZeroMemory(w, sizeof(*w));
            w->h = h;
            w->tid = me;
            w->ran = w->rank = 1;                  /* Venture takes 0 for "never seen" */
        }
        ReleaseSRWLockExclusive(&guard);
        return ok;
    }
    if (tid == me) return ok;                      /* its own time, and it can't be looked at from itself */
    if (due) mine = look(h, &ip);
    if (sampled || mine) p = classify(ip);
    /* most of them, so that one hiccup doesn't cost the window */
    if (mine && stopped_times >= 5 && stopped_long * 2 > stopped_times && InterlockedExchange(&open, 0)) {
        char text[160];
        wsprintfA(text, "jitmap: slow, but a look at a thread stops it for %u us here: too long, so no more of them this time", stopped_us());
        venture_log(text);
    }
    AcquireSRWLockExclusive(&guard);
    if ((w = by_handle(h))) {
        if (sampled || mine) {
            note(w, p, sampled);
            if (sampled && p.kind != WAIT) w->ran += LOOK_TICKS;
        }
        if (sampled) {
            give = w->ran;
        } else {
            /* Venture chooses the four with the most time since it last asked, a second ago */
            ULONGLONG since = w->ranked && now - w->ranked < 2000 ? now - w->ranked : 1000;
            if (open) w->rank += (LONG64)since * (w->tid == sender ? 1000 : w->share) * TICKS_MS / 1000;
            w->ranked = now;
            give = w->rank;
        }
    }
    ReleaseSRWLockExclusive(&guard);
    user->dwLowDateTime = (DWORD)give;
    user->dwHighDateTime = (DWORD)(give >> 32);
    return ok;
}

/* The exe closes a handle: the thread behind it is gone for Venture */
void look_closed(HANDLE h)
{
    struct watched *w;
    int have;
    if (!h) return;
    AcquireSRWLockShared(&guard);
    have = by_handle(h) != NULL;
    ReleaseSRWLockShared(&guard);
    if (!have) return;
    AcquireSRWLockExclusive(&guard);
    if ((w = by_handle(h))) ZeroMemory(w, sizeof(*w));
    ReleaseSRWLockExclusive(&guard);
}

static const char *find(const char *text, DWORD n, const char *what)
{
    DWORD m = lstrlenA(what), i;
    for (i = 0; i + m <= n; i++) if (text[i] == what[0] && !memcmp(text + i, what, m)) return text + i;
    return NULL;
}

/* "50.64" as 5064, 0 when there is no number */
static unsigned hundredths(const char *at, const char *end)
{
    unsigned whole = 0, part = 0, digits = 0;
    for (; at < end && *at >= '0' && *at <= '9' && whole < 100000; at++) whole = whole * 10 + (*at - '0');
    if (at < end && *at == '.')
        for (at++; at < end && *at >= '0' && *at <= '9' && digits < 2; at++, digits++) part = part * 10 + (*at - '0');
    return whole * 100 + (digits == 1 ? part * 10 : part);
}

/* Venture's line every 300 frames:
 *   "      6477.557   304 I [xr] Frames submitted=1800 xrEndFrame_errors=0 submission_fps=50.64 runtime_period_hz=90.00 ..."
 * The second column is the thread that wrote it, the one that hands the frames over. */
void look_line(const char *text, DWORD n)
{
    const char *frames = find(text, n, " [xr] Frames submitted="), *end = text + n, *rate, *period, *at;
    ULONGLONG now;
    DWORD tid = 0, unit = 1;
    unsigned got, want, i;

    if (!frames || slot_ip == TLS_OUT_OF_INDEXES || wine_has_times) return;
    close_when_over();
    if (!(rate = find(frames, (DWORD)(end - frames), "submission_fps=")) ||
        !(period = find(rate, (DWORD)(end - rate), "runtime_period_hz="))) return;
    got = hundredths(rate + 15, end);
    want = hundredths(period + 18, end);
    if (!got || !want) return;                     /* the first frame's line has no rate yet */
    at = frames - 1;                               /* the level letter, then the thread's number before it */
    if (at > text) at--;
    while (at > text && *at == ' ') at--;
    for (; at >= text && *at >= '0' && *at <= '9' && unit < 100000000; at--, unit *= 10) tid += (*at - '0') * unit;
    if (tid) sender = tid;
    if (got * 100ull >= want * 85ull || open) return;
    now = GetTickCount64();
    if (now < open_next) return;
    rate_got = got;
    rate_want = want;
    windows++;
    open_until = now + LOOK_SECONDS * 1000;
    open_next = now + (windows < 10 ? 60000 : 600000);
    AcquireSRWLockExclusive(&guard);               /* a new window counts from nothing */
    for (i = 0; i < WATCHED; i++) {
        watched[i].looks = watched[i].work = 0;
        ZeroMemory(watched[i].places, sizeof(watched[i].places));
    }
    stopped_ticks = stopped_times = stopped_long = 0;
    ReleaseSRWLockExclusive(&guard);
    InterlockedExchange(&open, 1);
}

void look_start(void)
{
    if (!real_GetThreadTimes || !real_GetThreadContext) {
        log_line("jitmap: this Venture doesn't ask for thread times: no looks at a slow game's threads");
        return;
    }
    slot_thread = TlsAlloc();
    slot_ip = TlsAlloc();
    /* a slot from 64 on takes memory at its first use, which can be while a thread is stopped */
    if (slot_thread >= TLS_MINIMUM_AVAILABLE || slot_ip >= TLS_MINIMUM_AVAILABLE) slot_ip = TLS_OUT_OF_INDEXES;
}
