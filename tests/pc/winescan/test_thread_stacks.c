/* SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * A program that searches its memory never meets Wine's own stacks (pc/wine-kit/patches/1908).
 *
 * Beyond: Two Souls 770 (1.4.13, "system xo violation"): the VR mod walks its memory with VirtualQuery, looks through what
 * is committed, private and read/write for a class (0x1417a9190), takes what is 0x20 bytes on for a handle and reads 0x20
 * bytes into that. kernel.txt: rbx 0x101439f850 (the find), rcx 0x80147bbc = ntdll.prx+0x2fbbc (the handle: the first byte
 * of Wine's pw_native_segv_handler), fault address 0x80147bdc, SYSTEM_XO_VIOLATION. The find lies in the signal stack of
 * the search's thread before, whose fault the log has a second earlier.
 *
 * Wine's own code (virtual_part.c, with and without the patch: run.sh) answers the mod's search here. The console's rule
 * is a page without access and no handler: reading it ends the child process, as it ends the game there. */
#include <assert.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

/* what virtual_part.c needs of Wine */
typedef uint8_t BYTE;
typedef uint32_t DWORD;
typedef int BOOL, NTSTATUS;
typedef uintptr_t UINT_PTR, ULONG_PTR;
typedef size_t SIZE_T;
enum { FALSE, TRUE };
#define STATUS_SUCCESS 0
#define STATUS_INVALID_PARAMETER ((int)0xC000000D)
#define STATUS_NO_MEMORY ((int)0xC0000017)
#define PAGE_NOACCESS 0x01
#define PAGE_READONLY 0x02
#define PAGE_READWRITE 0x04
#define PAGE_WRITECOPY 0x08
#define PAGE_EXECUTE 0x10
#define PAGE_EXECUTE_READ 0x20
#define PAGE_EXECUTE_READWRITE 0x40
#define PAGE_EXECUTE_WRITECOPY 0x80
#define PAGE_GUARD 0x100
#define MEM_COMMIT 0x1000
#define MEM_RESERVE 0x2000
#define MEM_FREE 0x10000
#define MEM_PRIVATE 0x20000
#define MEM_MAPPED 0x40000
#define MEM_IMAGE 0x1000000
#define SEC_FILE 0x800000
#define SEC_IMAGE 0x1000000
#define SEC_RESERVE 0x4000000
#define SEC_COMMIT 0x8000000
typedef struct {
    void *BaseAddress, *AllocationBase;
    DWORD AllocationProtect;
    SIZE_T RegionSize;
    DWORD State, Protect, Type;
} MEMORY_BASIC_INFORMATION;
struct wine_rb_entry { struct wine_rb_entry *left, *right; };
struct wine_rb_tree { struct wine_rb_entry *root; };
#define WINE_RB_ENTRY_VALUE(e, type, field) ((type *)((char *)(e) - offsetof(type, field)))
struct file_view { struct wine_rb_entry entry; void *base; size_t size; unsigned int protect; };
struct thread_data { int request_fd, reply_fd, wait_fd[2], alert_fd; };
static struct wine_rb_tree views_tree;
static char *working_set_limit = (char *)0x7fffffff0000;
static const UINT_PTR page_mask = 0xfff, limit_4g = 0x100000000;
static const SIZE_T signal_stack_mask = 0xffff, kernel_stack_size = 0x100000;
static int virtual_mutex;
#define ROUND_ADDR(addr, mask) ((void *)((UINT_PTR)(addr) & ~(UINT_PTR)(mask)))
#define server_enter_uninterrupted_section(m, s) ((void)(m), (void)(s))
#define server_leave_uninterrupted_section(m, s) ((void)(m), (void)(s))
#define VIRTUAL_DEBUG_DUMP_VIEW(v) ((void)(v))
static BOOL is_beyond_limit(const void *addr, size_t size, const void *limit) { return (const char *)addr + size > (const char *)limit; }

static struct made { struct file_view view; BYTE vprot; } made[16]; /* one protection a view is all this needs */
static int count;
static struct file_view *view_at(void *base, size_t size, unsigned int vprot)
{
    struct file_view *v = &made[count].view;
    struct wine_rb_entry **at = &views_tree.root;
    assert(count < 16);
    *v = (struct file_view){.base = base, .size = size, .protect = vprot};
    made[count++].vprot = (BYTE)vprot;
    while (*at) at = (char *)base < (char *)WINE_RB_ENTRY_VALUE(*at, struct file_view, entry)->base ? &(*at)->left : &(*at)->right;
    *at = &v->entry;
    return v;
}
static char *next_at = (char *)0x1014390000; /* where the report's thread had its stacks */
static NTSTATUS map_view(struct file_view **out, void *base, size_t size, unsigned int type, unsigned int vprot, ULONG_PTR low, ULONG_PTR high, size_t align)
{
    (void)type, (void)high, (void)align;
    char *want = base ? base : next_at, *got = mmap(want, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (got == MAP_FAILED || (UINT_PTR)got < low) return STATUS_NO_MEMORY;
    *out = view_at(got, size, vprot);
    next_at = got + size;
    return STATUS_SUCCESS;
}
static DWORD get_win32_prot(BYTE vprot, unsigned int map_prot);
static SIZE_T get_committed_size(struct file_view *view, void *base, size_t max, BYTE *vprot, BYTE mask)
{
    const size_t left = view->size - (size_t)((char *)base - (char *)view->base);
    (void)mask;
    *vprot = ((struct made *)view)->vprot;
    return left < max ? left : max;
}
struct thread_data *virtual_alloc_thread_data(void);
#include <virtual_part.c> /* run.sh says which: -I */
static DWORD get_win32_prot(BYTE vprot, unsigned int map_prot) { (void)map_prot; return VIRTUAL_Win32Flags[vprot & 0x0f]; }

#define CLASS 0x1417a9190ull
static int fails;
#define CHECK(ok, ...) do { if (!(ok)) { fails++; printf("  FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static uint64_t word(const void *at) { uint64_t v; memcpy(&v, at, 8); return v; }
/* the mod's IsLiveObject (player.cpp 1.1.0): the object's handle points back at it */
static int live(const char *obj)
{
    const uint64_t handle = word(obj + 0x20);
    if (handle < 0x10000) return 0;
    if (!((uint32_t)word((const void *)(uintptr_t)(handle + 0x20)) >> 29 & 1)) return 0;
    return word((const void *)(uintptr_t)(handle + 0x30)) == (uintptr_t)obj;
}
/* and its FindByVtables (heapscan.cpp): how many of the class, how many of them live; -1 when the walk went wrong */
static int search(int *alive, size_t *scanned)
{
    MEMORY_BASIC_INFORMATION m;
    int found = 0;
    *alive = 0, *scanned = 0;
    for (uintptr_t a = 0x10000; a < 0x7ff000000000ull; a += m.RegionSize) {
        if (fill_basic_memory_info((void *)a, &m)) break;
        if (!m.RegionSize || (uintptr_t)m.BaseAddress != a) return -1;
        if (m.State != MEM_COMMIT || m.Type != MEM_PRIVATE || m.Protect != PAGE_READWRITE) continue;
        *scanned += m.RegionSize;
        for (const char *p = m.BaseAddress; p < (char *)m.BaseAddress + m.RegionSize; p += 8)
            if (word(p) == CLASS) found++, *alive += live(p);
    }
    return found;
}

int main(void)
{
    const size_t page = (size_t)getpagesize();
    struct file_view *heap, *image;
    MEMORY_BASIC_INFORMATION m;
    struct thread_data *ended, *other;
    char *code = mmap(NULL, page, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0); /* ntdll.prx: not a view, and not to be read */
    int status, alive;
    size_t scanned;
    uint64_t v;

    assert(code != MAP_FAILED);
    ended = virtual_alloc_thread_data();
    other = virtual_alloc_thread_data();
    assert(ended && other && !map_view(&heap, NULL, 0x200000, 0, VPROT_READ | VPROT_WRITE | VPROT_COMMITTED, 0, 0, 0));
    assert(!map_view(&image, NULL, 0x40000, 0, VPROT_READ | VPROT_COMMITTED | SEC_IMAGE, 0, 0, 0));
    CHECK(ended->request_fd == -1 && ended->alert_fd == -1, "the thread's data is set up as before");
    /* the ended thread's signal stack as the record has it: the class, and 0x20 bytes on Wine's handler */
    v = CLASS, memcpy((char *)ended + 0xf850, &v, 8);
    v = (uintptr_t)code + 0xbbc % page, memcpy((char *)ended + 0xf870, &v, 8);
    /* a register saved in another thread's kernel stack, the same way */
    v = CLASS, memcpy((char *)other + 0x10000 + 0xfff00, &v, 8);
    v = (uintptr_t)code, memcpy((char *)other + 0x10000 + 0xfff20, &v, 8);
    /* and the game's own object, which the mod is after */
    char *obj = (char *)heap->base + 0x1230, *handle = (char *)heap->base + 0x8000;
    v = CLASS, memcpy(obj, &v, 8);
    v = (uintptr_t)handle, memcpy(obj + 0x20, &v, 8);
    v = 1u << 29, memcpy(handle + 0x20, &v, 8);
    v = (uintptr_t)obj, memcpy(handle + 0x30, &v, 8);

    fflush(stdout);
    const pid_t game = fork();
    if (!game) {
        signal(SIGSEGV, SIG_DFL), signal(SIGBUS, SIG_DFL);
        const int found = search(&alive, &scanned);
        _exit(found == 1 && alive == 1 && scanned == heap->size ? 0 : 1);
    }
    assert(game > 0 && waitpid(game, &status, 0) == game);
    CHECK(!WIFSIGNALED(status), "770: the search ended the game (signal %d): it read Wine's code through Wine's own stack", WTERMSIG(status));
    CHECK(WIFSIGNALED(status) || WEXITSTATUS(status) == 0, "the search finds the game's object, once, in the game's memory alone");

    /* what a program is told about the stacks: taken, whole, not to be used */
    assert(!fill_basic_memory_info((char *)ended + 0xf850, &m));
    CHECK(m.State == MEM_RESERVE && m.Protect == PAGE_NOACCESS && m.Type == MEM_PRIVATE, "a thread's stacks: state %x protection %x type %x", m.State, m.Protect, m.Type);
    CHECK(m.AllocationBase == (void *)ended && (char *)m.BaseAddress + m.RegionSize == (char *)ended + 0x110000, "all of them are one range, and it ends where they end");
    /* nothing else reads differently */
    assert(!fill_basic_memory_info(heap->base, &m));
    CHECK(m.State == MEM_COMMIT && m.Protect == PAGE_READWRITE && m.Type == MEM_PRIVATE && m.RegionSize == heap->size && m.AllocationBase == heap->base, "the game's own memory as before");
    assert(!fill_basic_memory_info(image->base, &m));
    CHECK(m.State == MEM_COMMIT && m.Protect == PAGE_READONLY && m.Type == MEM_IMAGE, "a module as before");
    assert(!fill_basic_memory_info(code, &m));
    CHECK(m.State == MEM_FREE, "Wine's code is no memory of the program's");
    printf("test_thread_stacks: %d failures\n", fails);
    return fails != 0;
}
