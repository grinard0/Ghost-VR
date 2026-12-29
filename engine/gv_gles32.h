/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * Let a PC game ask Mesa for an OpenGL ES 3.2 context.
 *
 * The kits' Mesa (libgallium_wgl.dll, Zink on the PS5's RADV) gives a game its OpenGL through WGL. Its
 * wglCreateContextAttribsARB checks the version asked for against a table first, and for an ES profile the table
 * stops at 3.1 (stw_ext_context.c: `majorVersion == 3 && minorVersion > 1` -> ERROR_INVALID_VERSION_ARB), though the
 * same Mesa makes ES 3.2 contexts through EGL and reports 3.2 when the driver has it. SDL2 asks WGL whenever the
 * extension list says ES works there (WGL_EXT_create_context_es2_profile) and the first context has
 * GL_ARB_ES3_2_compatibility, and both are so on the console. So Silent Hill 3 Quest VR (/gvr 738, SDL2 asking for
 * ES 3.2) stopped at once with "no OpenGL ES 3.2 context ...: Could not create GL context: ", SDL's text for a
 * failed WGL call whose error has no message (0x2095).
 *
 * The table now stops at 3.2. Past it Mesa still compares what was asked with the version the driver really offers
 * (st_api_create_context, ST_CONTEXT_ERROR_BAD_VERSION), so a driver without ES 3.2 still says no. The check is
 * found by its shape, not by a build's hash: `cmp $2,<minor>; setae; cmp $3,<major>; sete; ja` to the one place that
 * loads 0x2095, in 64-bit and 32-bit code. Exactly one such place, or nothing is written. Pure: an image in memory.
 */
#ifndef GV_GLES32_H
#define GV_GLES32_H
#include "gv_ownmem.h"

enum { GV_GLES32_ERROR = 0x2095 };   /* ERROR_INVALID_VERSION_ARB */

/* Length of `cmp $imm8, r/m32` (83 /7 ib, a REX before it in 64-bit code) at p, its immediate in *imm; 0 if not one. */
static size_t gv_gl_cmp(const uint8_t *p, size_t room, int x64, uint8_t *imm) {
    size_t i = x64 && room && (p[0] & 0xf0) == 0x40 ? 1 : 0;
    if (room < i + 3 || p[i] != 0x83 || ((p[i + 1] >> 3) & 7) != 7) return 0;
    const uint8_t modrm = p[i + 1], mod = modrm >> 6, rm = modrm & 7;
    i += 2;
    if (mod != 3 && rm == 4) {   /* SIB */
        if (room < i + 1) return 0;
        if (mod == 0 && (p[i] & 7) == 5) i += 4;
        i++;
    }
    if (mod == 0 && rm == 5) i += 4;
    else if (mod == 1) i += 1;
    else if (mod == 2) i += 4;
    if (room < i + 1) return 0;
    *imm = p[i];
    return i + 1;
}

/* Length of `set<cc> r8` (0f <op> with a register) at p; 0 if not one. */
static size_t gv_gl_set(const uint8_t *p, size_t room, int x64, uint8_t op) {
    const size_t i = x64 && room && (p[0] & 0xf0) == 0x40 ? 1 : 0;
    return room >= i + 3 && p[i] == 0x0f && p[i + 1] == op && (p[i + 2] >> 6) == 3 ? i + 3 : 0;
}

/* The minor version's immediate of the ES 3 check at code offset `at` (`va` its address), with the file offset of the
 * byte in *where; 0 if the code there isn't the check. */
static uint8_t gv_gl_check(const gv_om_pe *pe, size_t at, size_t room, uint32_t va, size_t *where) {
    const uint8_t *p = pe->d + at;
    uint8_t minor = 0, major = 0;
    size_t i = gv_gl_cmp(p, room, pe->x64, &minor), n;
    if (!i || (minor != 2 && minor != 3)) return 0;
    *where = at + i - 1;
    if (!(n = gv_gl_set(p + i, room - i, pe->x64, 0x93))) return 0;   /* setae */
    i += n;
    if (!(n = gv_gl_cmp(p + i, room - i, pe->x64, &major)) || major != 3) return 0;
    i += n;
    if (!(n = gv_gl_set(p + i, room - i, pe->x64, 0x94))) return 0;   /* sete */
    i += n;
    int64_t to;
    if (room >= i + 2 && p[i] == 0x77) to = (int64_t)va + (int64_t)i + 2 + (int8_t)p[i + 1];
    else if (room >= i + 6 && p[i] == 0x0f && p[i + 1] == 0x87) to = (int64_t)va + (int64_t)i + 6 + (int32_t)gv_om32(p + i + 2);
    else return 0;
    if (to < 0 || to > UINT32_MAX) return 0;
    const size_t t = gv_om_off(pe, (uint32_t)to, 5);   /* mov $0x2095,%ecx (64-bit) or push $0x2095 (32-bit) */
    if (!t || (pe->d[t] != 0xb9 && pe->d[t] != 0x68) || gv_om32(pe->d + t + 1) != GV_GLES32_ERROR) return 0;
    return minor;
}

static int gv_gles32(uint8_t *d, size_t n) {
    if (n < 0x200 || d[0] != 'M' || d[1] != 'Z') return GV_OWNMEM_NOT_PE;
    const size_t pe_at = gv_om32(d + 0x3c);
    if (pe_at > n || n - pe_at < 0x100 || memcmp(d + pe_at, "PE\0\0", 4)) return GV_OWNMEM_NOT_PE;
    const uint16_t magic = gv_om16(d + pe_at + 24);
    if (magic != 0x20b && magic != 0x10b) return GV_OWNMEM_NOT_PE;
    gv_om_pe pe = {.d = d, .n = n, .count = gv_om16(d + pe_at + 6), .x64 = magic == 0x20b};
    pe.sections = pe_at + 24 + gv_om16(d + pe_at + 20);
    if (!pe.count || pe.sections + pe.count * 40u > n) return GV_OWNMEM_NOT_PE;
    size_t site = 0, last = 0;   /* one check is seen from its REX byte and from the byte after it: counted once */
    unsigned todo = 0, done = 0;
    for (unsigned s = 0; s < pe.count; s++) {
        const uint8_t *h = d + pe.sections + s * 40;
        if (!(gv_om32(h + 36) & 0x20000000)) continue;   /* code only */
        const uint32_t va = gv_om32(h + 12), raw_size = gv_om32(h + 16), raw = gv_om32(h + 20);
        if (raw > n || raw_size > n - raw) return GV_OWNMEM_NOT_PE;
        for (uint32_t i = 0; i + 16 <= raw_size; i++) {
            size_t where = 0;
            const uint8_t minor = gv_gl_check(&pe, raw + i, raw_size - i, va + i, &where);
            if (!minor || where == last) continue;
            last = where;
            if (minor == 2) { todo++; site = where; }
            else done++;
        }
    }
    if (todo + done != 1) return GV_OWNMEM_OTHER_CODE;
    if (done) return GV_OWNMEM_DONE;
    d[site] = 3;   /* ES 3.x: a minor version over 2 is refused, no longer one over 1 */
    return GV_OWNMEM_OK;
}

static const char *gv_gles32_why(int code) {
    switch (code) {
        case GV_OWNMEM_OK: return "ES 3.2 contexts may be asked for";
        case GV_OWNMEM_OTHER_CODE: return "its version check isn't the one known (none, or more than one)";
        default: return gv_ownmem_why(code);
    }
}
#endif
