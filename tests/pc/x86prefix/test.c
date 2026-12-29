/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* 32-bit programs on wowprospero's translator: a prefix that a processor ignores changes nothing.
 * Alien: Isolation (report 760) ended before its first window: its steam_api.dll has "rep pushfd",
 *   untranslatable instruction at eip 0x7b7d1971: f3 9c 8f 44 24 24 c6 44
 *   "steam_api.dll" failed to initialize, aborting
 * Each instruction runs with and without the prefix, as wine/wowprospero/unix.c runs it: the engine, and the host
 * fallback for what that leaves. Everything has to come out the same but eip, which is further by the prefix.
 * Then by the fallback alone, where it takes the instruction without the prefix. */
#include "pw_x86_engine.h"
#include "pw_x86_hostexec.h"
#include "pw_vm_posix.h"
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

enum { SPAN = 0x40000, CODE = 0x1000, DATA = 0x20000, STACK = 0x3f000, ENTRIES = 512 };
static uint8_t *guest;
static uint32_t low;
static PwX86HostExec host;
static int failures, checks;

static int view(void *opaque, uint32_t pc, const uint8_t **data, size_t *bytes)
{
    (void)opaque;
    if (pc < low + CODE || pc >= low + DATA) return PW_ERR_NOT_FOUND;
    *data = (const uint8_t *)(uintptr_t)pc;
    *bytes = low + DATA - pc;
    return PW_OK;
}

typedef struct { PwX86State s; uint8_t data[0x1000], stack[0x200]; int status; } Run;

/* code, then a jump to itself, which is where the run ends */
static Run run(const uint8_t *code, size_t n, unsigned engine, unsigned zero)
{
    static PwX86CacheEntry entries[ENTRIES];
    static PwX86Engine e;
    PwVmBackend vm;
    PwX86StepReport step;
    Run r;
    const uint32_t end = low + CODE + (uint32_t)n;

    memset(&r, 0, sizeof(r));
    memset(guest + CODE, 0xcc, 0x100);
    memcpy(guest + CODE, code, n);
    for (unsigned i = 0; i < 0x1000; i++) guest[DATA + i] = (uint8_t)(i * 7 + 3);
    for (unsigned i = 0; i < 0x200; i++) guest[STACK - 0x100 + i] = (uint8_t)(i * 5 + 1);
    memcpy(guest + STACK, &(uint32_t){ low + DATA + 0x40 }, 4);
    pw_vm_posix_backend(&vm);
    if (pw_x86_engine_init(&e, &vm, entries, ENTRIES, 1u << 20, 1, view, NULL) != PW_OK ||
        pw_x86_engine_set_counters(&e, 0) != PW_OK ||
        pw_x86_engine_set_flat_memory(&e, low, low + SPAN) != PW_OK ||
        pw_x86_engine_set_reencode(&e, 1) != PW_OK ||
        pw_x86_engine_set_native_fp(&e, 1) != PW_OK ||
        pw_x86_engine_set_quantum(&e, 1) != PW_OK) { r.status = -99; return r; }
    pw_x86_hostexec_reset(&host);
    r.s.eip = low + CODE;
    r.s.stack_low = low; r.s.stack_high = low + SPAN;
    r.s.memory_count = 1;
    r.s.memory[0].low = low; r.s.memory[0].high = (uint64_t)low + SPAN;
    r.s.memory[0].permissions = PW_X86_READ | PW_X86_WRITE;
    for (unsigned g = 0; g < 8; g++) r.s.gpr[g] = 0x01234567u * (g + 1);
    r.s.gpr[1] = 3; r.s.gpr[3] = low + DATA + 0x200;
    r.s.gpr[4] = low + STACK; r.s.gpr[5] = low + STACK + 0x20;
    r.s.gpr[6] = low + DATA + 0x80; r.s.gpr[7] = low + DATA + 0x180;
    r.s.eflags = zero ? 0x2 | 0x040 | 0x001 : 0x2 | 0x080 | 0x800;
    r.s.fs_base = low + DATA;
    pw_guest_fp_init(&r.s.fp);
    for (unsigned i = 0; i < 64 && r.s.eip != end; i++) {
        r.status = engine ? pw_x86_engine_step(&e, &r.s, &step) : PW_ERR_UNSUPPORTED;
        if (r.status == PW_ERR_UNSUPPORTED) {
            pw_x86_commit_canonical_flags(&r.s);
            pw_x86_engine_fp_sync(&e, &r.s);
            r.status = pw_x86_hostexec_step(&host, &r.s, (const uint8_t *)(uintptr_t)r.s.eip, 15);
        }
        if (r.status != PW_OK || r.s.eip < low + CODE || r.s.eip > end) break;
    }
    pw_x86_commit_canonical_flags(&r.s);
    pw_x86_engine_fp_sync(&e, &r.s);
    memcpy(r.data, guest + DATA, sizeof(r.data));
    memcpy(r.stack, guest + STACK - 0x100, sizeof(r.stack));
    pw_x86_engine_destroy(&e);
    return r;
}

static void hex(const uint8_t *b, size_t n) { while (n--) fprintf(stderr, " %02x", *b++); }

static void same(const uint8_t *prefix, size_t prefixes, const uint8_t *code, size_t n)
{
    uint8_t with[32];
    memcpy(with, prefix, prefixes); memcpy(with + prefixes, code, n);
    for (unsigned mode = 0; mode < 4; mode++) {
        const Run a = run(code, n, mode & 1, mode >> 1), b = run(with, n + prefixes, mode & 1, mode >> 1);
        const char *what = NULL;
        if (!(mode & 1) && a.status != PW_OK) continue;   /* the fallback leaves it to the engine */
        checks++;
        if (a.status != PW_OK) what = "not taken even without the prefix";
        else if (b.status != PW_OK) what = "not taken with the prefix";
        else if (b.s.eip - a.s.eip != prefixes) what = "another eip";
        else if (memcmp(a.s.gpr, b.s.gpr, sizeof(a.s.gpr))) what = "other registers";
        else if ((a.s.eflags ^ b.s.eflags) & 0x240cd5) what = "other flags";
        else if (memcmp(a.data, b.data, sizeof(a.data)) || memcmp(a.stack, b.stack, sizeof(a.stack))) what = "other memory";
        if (!what) continue;
        failures++;
        fprintf(stderr, "FAIL (%s):", mode & 1 ? "engine" : "fallback"); hex(prefix, prefixes); fprintf(stderr, " |"); hex(code, n);
        fprintf(stderr, ": %s\n", what);
    }
}

#define I(...) { { __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }) }
typedef struct { uint8_t code[8]; size_t n; } Code;

int main(void)
{
    PwVmBackend vm;
    /* what the report's two places run: rep pushfd; pop [esp+24h]; mov byte [esp+4], 5 */
    static const uint8_t packed[] = { 0x9c, 0x8f, 0x44, 0x24, 0x24, 0xc6, 0x44, 0x24, 0x04, 0x05 };
    /* no memory operand: a segment or an address size does nothing either */
    static const Code plain[] = {
        I(0x9c), I(0x9d), I(0x66, 0x9c), I(0x40), I(0x48), I(0x4f), I(0x50), I(0x58), I(0x60), I(0x61), I(0x68, 1, 2, 3, 4),
        I(0x6a, 0x85), I(0x05, 1, 2, 3, 4), I(0x15, 1, 2, 3, 4), I(0x3c, 0x67), I(0x3d, 1, 2, 3, 4), I(0x91), I(0x98), I(0x99),
        I(0x9e), I(0x9f), I(0xa8, 1), I(0xa9, 1, 0, 0, 0), I(0xb1, 7), I(0xbb, 1, 2, 3, 4), I(0xc9), I(0xf5), I(0xf8), I(0xf9),
        I(0xfc), I(0x27), I(0x37), I(0xd4, 10), I(0xd5, 10), I(0xc8, 8, 0, 0), I(0x06), I(0x1e),
    };
    /* with one: only the repeat prefixes do nothing */
    static const Code memory[] = {
        I(0x01, 0x06), I(0x03, 0x06), I(0x33, 0xc1), I(0x80, 0x06, 1), I(0x81, 0x06, 1, 2, 3, 4), I(0x85, 0x06), I(0x87, 0x06),
        I(0x88, 0x07), I(0x89, 0x07), I(0x8b, 0x06), I(0x8d, 0x46, 4), I(0x8f, 0x44, 0x24, 0x24), I(0xc1, 0xe0, 3), I(0xd3, 0x06),
        I(0xc6, 0x06, 9), I(0xc7, 0x06, 1, 2, 3, 4), I(0xf6, 0x16), I(0xf7, 0x1e), I(0xfe, 0x06), I(0xff, 0x0e), I(0xff, 0x36),
        I(0xd7), I(0x0f, 0x44, 0x06), I(0x0f, 0x94, 0x06), I(0x0f, 0xb6, 0x06), I(0x0f, 0xbf, 0x06), I(0x0f, 0xa3, 0xc8),
        I(0x0f, 0xba, 0x2e, 3), I(0x0f, 0xa4, 0xc8, 3), I(0x0f, 0xaf, 0x06), I(0xf0, 0x0f, 0xb1, 0x0e), I(0xf0, 0x0f, 0xc1, 0x0e),
        I(0x0f, 0xc8), I(0xe3, 0x00), I(0xe2, 0x00), I(0x74, 0x00), I(0xeb, 0x00), I(0x0f, 0x84, 0, 0, 0, 0),
    };
    static const uint8_t repeats[] = { 0xf3, 0xf2 }, others[] = { 0x64, 0x65, 0x67, 0x2e, 0x3e };
    static const uint8_t strings[][2] = { { 0xf3, 0xa4 }, { 0xf3, 0xab }, { 0xf2, 0xae }, { 0xf3, 0xa6 } };

    guest = mmap(NULL, SPAN, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    low = (uint32_t)(uintptr_t)guest;
    if (guest == MAP_FAILED || (uintptr_t)guest != low || pw_vm_posix_backend(&vm) != PW_OK ||
        pw_x86_hostexec_init(&host, &vm, 1u << 20) != PW_OK) return 2;
    same((const uint8_t[]){ 0xf3 }, 1, packed, sizeof(packed));
    for (unsigned p = 0; p < 2; p++) {
        for (size_t i = 0; i < sizeof(plain) / sizeof(plain[0]); i++) same(&repeats[p], 1, plain[i].code, plain[i].n);
        for (size_t i = 0; i < sizeof(memory) / sizeof(memory[0]); i++) same(&repeats[p], 1, memory[i].code, memory[i].n);
    }
    for (unsigned p = 0; p < sizeof(others); p++)
        for (size_t i = 0; i < sizeof(plain) / sizeof(plain[0]); i++) same(&others[p], 1, plain[i].code, plain[i].n);
    same((const uint8_t[]){ 0xf3, 0xf3 }, 2, packed, sizeof(packed));
    same((const uint8_t[]){ 0x2e, 0xf2, 0x64 }, 3, packed, 1);
    /* where a repeat prefix means something, it still does: ecx counts down */
    for (unsigned i = 0; i < 4; i++)
        for (unsigned mode = 0; mode < 2; mode++) {
            const Run r = run(strings[i], 2, mode, 0);
            checks++;
            if (r.status == PW_OK && r.s.gpr[1] != 3 && r.s.gpr[7] != low + DATA + 0x180) continue;
            failures++; fprintf(stderr, "FAIL: %02x %02x no longer repeats (status %d, ecx %u)\n", strings[i][0], strings[i][1], r.status, r.s.gpr[1]);
        }
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
