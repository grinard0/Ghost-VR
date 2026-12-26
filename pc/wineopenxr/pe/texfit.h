// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
/*
 * Large textures a size smaller when the console's memory runs low, for every Direct3D 11 game (Kayak VR 598, Arizona
 * Sunshine Remake 661, Gunman Contracts 572, MADiSON 581, Blade and Sorcery 591: a PC's textures loaded until nothing
 * was left of the 12 GB the game, Wine and the graphics share, then the game stopped).
 *
 * PS5XR says how large a new texture may be (xrTextureLimitPS5XR). A texture over that is made without its largest mip
 * levels, and the game goes on seeing the one it asked for: its size (GetDesc), its mip levels by number in views,
 * uploads and copies. What it writes to a level that isn't there is dropped. A shader samples by 0..1, so the picture is
 * the same at half the detail, with a quarter of the memory.
 *
 * Only what games load from disk: block compressed (BC1-BC7), read by shaders alone, with mip levels, never mapped.
 * The limit only goes down while a game runs, so a level copied out of an older texture into a larger one (Unreal's and
 * Unity's texture streaming) is always there: texture sizes are cut to the same side, not by the same number of levels.
 *
 * The methods are replaced in the device's, contexts' and textures' tables, which all objects of a kind share.
 * The includer gives: UINT texfit_limit(void) and void texfit_log(const char *format, ...).
 */
#ifndef TEXFIT_H
#define TEXFIT_H
#include <windows.h>
#include <d3d11_1.h>
#include <d3d11_3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* one texture without its first `cut` levels; it goes when the texture does (its private data) */
struct texfit
{
    IUnknown iface;
    LONG refs;
    struct texfit *next;
    ID3D11Resource *key;
    UINT cut;
    D3D11_TEXTURE2D_DESC asked;
};

#define TEXFIT_BUCKETS 4096u
static struct texfit *texfit_table[TEXFIT_BUCKETS];
static SRWLOCK texfit_lock = SRWLOCK_INIT;
static LONG texfit_count;          /* textures cut that are alive */
static LONG64 texfit_saved;        /* bytes their missing levels would have taken */
static DWORD texfit_inside = TLS_OUT_OF_INDEXES;   /* a replaced method calling another of DXVK's */
static const GUID texfit_guid = {0x6f1cbe0a, 0x2a53, 0x4d1c, {0x9c, 0x7e, 0x31, 0x0d, 0x5b, 0x77, 0x42, 0x19}};

static UINT texfit_limit(void);
#ifndef texfit_log
static void texfit_log(const char *format, ...);
#endif

static UINT texfit_bucket(const void *p) { return (UINT)(((ULONG_PTR)p >> 4) ^ ((ULONG_PTR)p >> 16)) & (TEXFIT_BUCKETS - 1); }

static HRESULT STDMETHODCALLTYPE texfit_QueryInterface(IUnknown *iface, REFIID iid, void **out)
{
    if (!IsEqualIID(iid, &IID_IUnknown)) { *out = NULL; return E_NOINTERFACE; }
    IUnknown_AddRef(iface);
    *out = iface;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE texfit_AddRef(IUnknown *iface) { return InterlockedIncrement(&((struct texfit *)iface)->refs); }
static ULONG STDMETHODCALLTYPE texfit_Release(IUnknown *iface)
{
    struct texfit *t = (struct texfit *)iface, **at;
    const ULONG left = InterlockedDecrement(&t->refs);
    if (left) return left;
    AcquireSRWLockExclusive(&texfit_lock);
    for (at = &texfit_table[texfit_bucket(t->key)]; *at && *at != t; at = &(*at)->next) {}
    if (*at) { *at = t->next; InterlockedDecrement(&texfit_count); }
    ReleaseSRWLockExclusive(&texfit_lock);
    HeapFree(GetProcessHeap(), 0, t);
    return 0;
}
static CONST_VTBL IUnknownVtbl texfit_vtbl = {texfit_QueryInterface, texfit_AddRef, texfit_Release};

/* What was asked for a texture that was cut; FALSE for any other resource. */
static BOOL texfit_of(const void *resource, UINT *cut, D3D11_TEXTURE2D_DESC *asked)
{
    const struct texfit *t;
    BOOL found = FALSE;
    if (!resource || !*(volatile LONG *)&texfit_count) return FALSE;
    AcquireSRWLockShared(&texfit_lock);
    for (t = texfit_table[texfit_bucket(resource)]; t && t->key != resource; t = t->next) {}
    if (t)
    {
        *cut = t->cut;
        if (asked) *asked = t->asked;
        found = TRUE;
    }
    ReleaseSRWLockShared(&texfit_lock);
    return found;
}

static BOOL texfit_enter(void)
{
    if (TlsGetValue(texfit_inside)) return FALSE;
    TlsSetValue(texfit_inside, (void *)1);
    return TRUE;
}
static void texfit_leave(BOOL entered) { if (entered) TlsSetValue(texfit_inside, NULL); }

static BOOL texfit_block_format(DXGI_FORMAT f)
{
    return (f >= DXGI_FORMAT_BC1_TYPELESS && f <= DXGI_FORMAT_BC5_SNORM) || (f >= DXGI_FORMAT_BC6H_TYPELESS && f <= DXGI_FORMAT_BC7_UNORM_SRGB);
}
static UINT64 texfit_level_bytes(const D3D11_TEXTURE2D_DESC *d, UINT level)
{
    const UINT w = d->Width >> level ? d->Width >> level : 1, h = d->Height >> level ? d->Height >> level : 1;
    const BOOL half = (d->Format >= DXGI_FORMAT_BC1_TYPELESS && d->Format <= DXGI_FORMAT_BC1_UNORM_SRGB) ||
                      (d->Format >= DXGI_FORMAT_BC4_TYPELESS && d->Format <= DXGI_FORMAT_BC4_SNORM);
    return (UINT64)((w + 3) / 4) * ((h + 3) / 4) * (half ? 8 : 16);
}

/* How many of a texture's first levels go: until its longer side is within the limit, with three left at least. */
static UINT texfit_cut(const D3D11_TEXTURE2D_DESC *d, UINT *levels, UINT limit)
{
    const UINT side = d->Width > d->Height ? d->Width : d->Height;
    UINT full = 1, n = 0;
    while (side >> full) full++;
    *levels = d->MipLevels ? d->MipLevels : full;
    if (!limit || side <= limit || d->Usage == D3D11_USAGE_DYNAMIC || d->Usage == D3D11_USAGE_STAGING || d->CPUAccessFlags ||
        d->BindFlags != D3D11_BIND_SHADER_RESOURCE || d->SampleDesc.Count > 1 || !texfit_block_format(d->Format) ||
        (d->MiscFlags & ~(UINT)(D3D11_RESOURCE_MISC_RESOURCE_CLAMP | D3D11_RESOURCE_MISC_TEXTURECUBE))) return 0;
    while (side >> n > limit && n + 3 < *levels) n++;
    /* a block compressed texture's largest level is made of whole blocks */
    while (n && ((d->Width >> n) % 4 || (d->Height >> n) % 4 || d->Width % (1u << n) || d->Height % (1u << n))) n--;
    return n;
}

/* -- what the game's textures hold, said when memory runs low ------------------------- */
/* Ghostrunner 734 (UEVR, 3400x3468 an eye): DXVK's heap filled within a second of the first frame (+7170 MB of graphics
 * memory, six 186 MB and eight 95 MB blocks among it) and again 35 s after a new game started, until DXVK refused
 * allocations of 186 to 250 MB and the game was gone. Nothing said whose textures those were: render targets at the eye
 * size (a smaller size next launch helps), textures loaded from disk (the limit above helps), or neither (buffers,
 * DXVK's own). Every 2D texture made through the device from VR's start carries one of these until it goes; the lines
 * come when the texture limit falls and when Direct3D 11 refuses a texture. */
struct texheld
{
    IUnknown iface;
    LONG refs;
    struct texheld *prev, *next;
    UINT64 bytes;
    UINT w, h, format, made, cut;
    const char *from;   /* the caller's module base */
};
static struct texheld texheld_all = {{0}, 0, &texheld_all, &texheld_all};
static SRWLOCK texheld_lock = SRWLOCK_INIT;
static LONG64 texheld_bytes[2];   /* loaded, made by the GPU (render targets, depth, unordered access) */
static LONG texheld_count[2];
static const GUID texheld_guid = {0x0b6d5e21, 0x7c4f, 0x4e0b, {0x8a, 0x61, 0x5d, 0x2f, 0x93, 0x0c, 0x71, 0xe4}};

static HRESULT STDMETHODCALLTYPE texheld_QueryInterface(IUnknown *iface, REFIID iid, void **out)
{
    if (!IsEqualIID(iid, &IID_IUnknown)) { *out = NULL; return E_NOINTERFACE; }
    IUnknown_AddRef(iface);
    *out = iface;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE texheld_AddRef(IUnknown *iface) { return InterlockedIncrement(&((struct texheld *)iface)->refs); }
static ULONG STDMETHODCALLTYPE texheld_Release(IUnknown *iface)
{
    struct texheld *t = (struct texheld *)iface;
    const ULONG left = InterlockedDecrement(&t->refs);
    if (left) return left;
    AcquireSRWLockExclusive(&texheld_lock);
    if (t->next)
    {
        t->prev->next = t->next, t->next->prev = t->prev;
        texheld_bytes[t->made] -= (LONG64)t->bytes, texheld_count[t->made]--;
    }
    ReleaseSRWLockExclusive(&texheld_lock);
    HeapFree(GetProcessHeap(), 0, t);
    return 0;
}
static CONST_VTBL IUnknownVtbl texheld_vtbl = {texheld_QueryInterface, texheld_AddRef, texheld_Release};

/* bits a pixel; block compressed formats by their 4x4 blocks */
static UINT texheld_bits(UINT f)
{
    if (f >= 1 && f <= 4) return 128;
    if (f >= 5 && f <= 8) return 96;
    if (f >= 9 && f <= 22) return 64;
    if ((f >= 48 && f <= 59) || f == 68 || f == 69 || f == 85 || f == 86 || f == 115) return 16;
    if (f >= 60 && f <= 65) return 8;
    if (f == 66) return 1;
    if ((f >= 70 && f <= 72) || (f >= 79 && f <= 81)) return 4;
    if ((f >= 73 && f <= 78) || (f >= 82 && f <= 84) || (f >= 94 && f <= 99)) return 8;
    return 32;
}
static BOOL texheld_block(UINT f) { return texfit_block_format((DXGI_FORMAT)f); }
static UINT64 texheld_size(const D3D11_TEXTURE2D_DESC *d)
{
    const UINT bits = texheld_bits(d->Format), block = texheld_block(d->Format);
    UINT64 all = 0;
    UINT l, levels = d->MipLevels;
    if (!levels)
        for (levels = 1; (d->Width | d->Height) >> levels; levels++) {}
    for (l = 0; l < levels; l++)
    {
        UINT64 w = d->Width >> l ? d->Width >> l : 1, h = d->Height >> l ? d->Height >> l : 1;
        if (block) w = (w + 3) & ~3ull, h = (h + 3) & ~3ull;
        all += (w * h * bits + 7) / 8;
    }
    return all * (d->ArraySize ? d->ArraySize : 1) * (d->SampleDesc.Count ? d->SampleDesc.Count : 1);
}
static const char *texheld_format(UINT f, char *buf, size_t cap)
{
    static const struct { UINT f; const char *name; } names[] = {
        {2, "RGBA32F"}, {10, "RGBA16F"}, {11, "RGBA16"}, {16, "RG32F"}, {19, "R32G8X24"}, {20, "D32S8"}, {24, "RGB10A2"},
        {26, "R11G11B10F"}, {27, "RGBA8"}, {28, "RGBA8"}, {29, "RGBA8 sRGB"}, {34, "RG16F"}, {39, "R32"}, {40, "D32F"},
        {41, "R32F"}, {44, "R24G8"}, {45, "D24S8"}, {49, "RG8"}, {53, "R16"}, {54, "R16F"}, {55, "D16"}, {61, "R8"},
        {71, "BC1"}, {72, "BC1 sRGB"}, {74, "BC2"}, {77, "BC3"}, {78, "BC3 sRGB"}, {80, "BC4"}, {83, "BC5"}, {87, "BGRA8"},
        {90, "BGRA8"}, {91, "BGRA8 sRGB"}, {95, "BC6H"}, {98, "BC7"}, {99, "BC7 sRGB"}};
    UINT i;
    for (i = 0; i < sizeof names / sizeof *names; i++)
        if (names[i].f == f) return names[i].name;
    snprintf(buf, cap, "format %u", f);
    return buf;
}

/* the module a call came from: its base, from the few seen so far (no loader lock after the first call from each) */
static const char *texheld_module(const void *pc)
{
    static struct { const char *base; SIZE_T size; } seen[32];
    static volatile LONG n;
    const char *p = pc;
    HMODULE m;
    LONG i;
    for (i = 0; i < n; i++)
        if (p >= seen[i].base && p < seen[i].base + seen[i].size) return seen[i].base;
    if (!pc || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, pc, &m))
        return NULL;
    AcquireSRWLockExclusive(&texheld_lock);
    if (n < (LONG)(sizeof seen / sizeof *seen))
    {
        const IMAGE_DOS_HEADER *dos = (const void *)m;
        const IMAGE_NT_HEADERS *nt = (const void *)((const char *)m + dos->e_lfanew);
        seen[n].base = (const char *)m, seen[n].size = nt->OptionalHeader.SizeOfImage;
        InterlockedIncrement(&n);
    }
    ReleaseSRWLockExclusive(&texheld_lock);
    return (const char *)m;
}
static const char *texheld_name(const char *base, char *buf, DWORD cap)
{
    const char *slash;
    DWORD got = base ? GetModuleFileNameA((HMODULE)base, buf, cap) : 0;
    if (!got || got >= cap) return "?";
    slash = strrchr(buf, '\\');
    return slash ? slash + 1 : buf;
}

static BOOL texheld_made(UINT bind) { return !!(bind & (D3D11_BIND_RENDER_TARGET | D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_UNORDERED_ACCESS)); }

/* the texture that was made (cut: without its first levels) */
static void texheld_add(ID3D11Texture2D *texture, const D3D11_TEXTURE2D_DESC *made, UINT cut, const void *pc)
{
    struct texheld *t = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *t);
    if (!t) return;
    t->iface.lpVtbl = (void *)&texheld_vtbl;
    t->refs = 1;
    t->bytes = texheld_size(made);
    t->w = made->Width << cut, t->h = made->Height << cut, t->format = made->Format, t->cut = cut;
    t->made = texheld_made(made->BindFlags);
    t->from = texheld_module(pc);
    AcquireSRWLockExclusive(&texheld_lock);
    t->prev = texheld_all.prev, t->next = &texheld_all;
    texheld_all.prev->next = t, texheld_all.prev = t;
    texheld_bytes[t->made] += (LONG64)t->bytes, texheld_count[t->made]++;
    ReleaseSRWLockExclusive(&texheld_lock);
    ID3D11Texture2D_SetPrivateDataInterface(texture, &texheld_guid, &t->iface);
    texheld_Release(&t->iface);   /* the texture holds it now; one that couldn't take it leaves the list here */
}

/* The tally: the totals, then the largest kinds (same size, format, kind and module) on lines of their own. */
#define TEXHELD_GROUPS 512
struct texheld_group { UINT64 bytes; UINT w, h, format, made, n, cut; const char *from; };
static int texheld_by_bytes(const void *a, const void *b)
{
    const UINT64 x = ((const struct texheld_group *)a)->bytes, y = ((const struct texheld_group *)b)->bytes;
    return x < y ? 1 : x > y ? -1 : 0;
}
static void texheld_tally(const char *why)
{
    struct texheld_group *g = HeapAlloc(GetProcessHeap(), 0, TEXHELD_GROUPS * sizeof *g);
    UINT n = 0, i, more = 0;
    LONG64 bytes[2];
    LONG count[2];
    const struct texheld *t;
    char line[480], name[MAX_PATH], fmt[24];
    size_t at;
    if (!g) return;
    AcquireSRWLockShared(&texheld_lock);
    bytes[0] = texheld_bytes[0], bytes[1] = texheld_bytes[1], count[0] = texheld_count[0], count[1] = texheld_count[1];
    for (t = texheld_all.next; t != &texheld_all; t = t->next)
    {
        for (i = 0; i < n; i++)
            if (g[i].w == t->w && g[i].h == t->h && g[i].format == t->format && g[i].made == t->made && g[i].from == t->from)
                break;
        if (i == n && n == TEXHELD_GROUPS) { more++; continue; }
        if (i == n) { g[n].bytes = 0, g[n].w = t->w, g[n].h = t->h, g[n].format = t->format, g[n].made = t->made, g[n].n = 0;
                      g[n].cut = 0, g[n].from = t->from, n++; }
        g[i].bytes += t->bytes, g[i].n++, g[i].cut += !!t->cut;
    }
    ReleaseSRWLockShared(&texheld_lock);
    qsort(g, n, sizeof *g, texheld_by_bytes);
    texfit_log("textures held %s: %lld MB in %ld made by the GPU (render targets, depth, unordered access), %lld MB in %ld "
               "loaded, %ld of them made smaller (2D textures the game and its mods made since VR started)%s", why,
               (long long)(bytes[1] >> 20), count[1], (long long)(bytes[0] >> 20), count[0], texfit_count,
               more ? ", and more kinds than counted" : "");
    for (i = 0, at = 0, line[0] = 0; i < n && i < 8; i++)
    {
        int k = snprintf(line + at, sizeof line - at, "%s%ux%u %s %s x%u %lld MB%s from %s", at ? "; " : "", g[i].w, g[i].h,
                         texheld_format(g[i].format, fmt, sizeof fmt), g[i].made ? "target" : "loaded", g[i].n,
                         (long long)(g[i].bytes >> 20), g[i].cut ? " (made smaller)" : "", texheld_name(g[i].from, name, sizeof name));
        if (k < 0 || (size_t)k >= sizeof line - at) { line[at] = 0; break; }
        at += (size_t)k;
        if (i % 4 == 3 || i + 1 == n)
        {
            texfit_log("textures held, the largest kinds: %s", line);
            at = 0, line[0] = 0;
        }
    }
    HeapFree(GetProcessHeap(), 0, g);
}

/* the limit fell (or first came): the textures as they are then */
static void texheld_limit(UINT limit)
{
    static volatile LONG last;
    const LONG was = last;
    char why[64];
    if (!limit || (was && (UINT)was <= limit) || InterlockedCompareExchange(&last, (LONG)limit, was) != was) return;
    snprintf(why, sizeof why, "as the texture limit fell to %u", limit);
    texheld_tally(why);
}

/* Direct3D 11 refused a texture: what was asked, by whom, and what is held (the first three times, then at each doubling) */
static void texheld_refused(const D3D11_TEXTURE2D_DESC *d, HRESULT hr, const void *pc)
{
    static volatile LONG refused;
    const LONG n = InterlockedIncrement(&refused);
    char name[MAX_PATH], fmt[24];
    if (n > 3 && (n & (n - 1))) return;
    texfit_log("textures: Direct3D 11 refused a %ux%u %s %s of %u levels x%u (%lld MB, hr 0x%08lx) for %s, %ld refused so far",
               d->Width, d->Height, texheld_format(d->Format, fmt, sizeof fmt), texheld_made(d->BindFlags) ? "target" : "texture",
               d->MipLevels, d->ArraySize, (long long)(texheld_size(d) >> 20), (unsigned long)hr,
               texheld_name(texheld_module(pc), name, sizeof name), n);
    texheld_tally("when it was refused");
}

/* -- the replaced methods ------------------------------------------------------------ */
static struct
{
    HRESULT (STDMETHODCALLTYPE *CreateTexture2D)(ID3D11Device *, const D3D11_TEXTURE2D_DESC *, const D3D11_SUBRESOURCE_DATA *, ID3D11Texture2D **);
    HRESULT (STDMETHODCALLTYPE *CreateShaderResourceView)(ID3D11Device *, ID3D11Resource *, const D3D11_SHADER_RESOURCE_VIEW_DESC *, ID3D11ShaderResourceView **);
    HRESULT (STDMETHODCALLTYPE *CreateDeferredContext)(ID3D11Device *, UINT, ID3D11DeviceContext **);
    HRESULT (STDMETHODCALLTYPE *CreateTexture2D1)(ID3D11Device3 *, const D3D11_TEXTURE2D_DESC1 *, const D3D11_SUBRESOURCE_DATA *, ID3D11Texture2D1 **);
    HRESULT (STDMETHODCALLTYPE *CreateShaderResourceView1)(ID3D11Device3 *, ID3D11Resource *, const D3D11_SHADER_RESOURCE_VIEW_DESC1 *, ID3D11ShaderResourceView1 **);
    void (STDMETHODCALLTYPE *GetDesc)(ID3D11Texture2D *, D3D11_TEXTURE2D_DESC *);
    void (STDMETHODCALLTYPE *GetDesc1)(ID3D11Texture2D1 *, D3D11_TEXTURE2D_DESC1 *);
} texfit_real;

/* DXVK's immediate and deferred contexts are two classes: each table keeps its own methods. */
struct texfit_context
{
    const void *table;
    void (STDMETHODCALLTYPE *UpdateSubresource)(ID3D11DeviceContext *, ID3D11Resource *, UINT, const D3D11_BOX *, const void *, UINT, UINT);
    void (STDMETHODCALLTYPE *CopySubresourceRegion)(ID3D11DeviceContext *, ID3D11Resource *, UINT, UINT, UINT, UINT, ID3D11Resource *, UINT, const D3D11_BOX *);
    void (STDMETHODCALLTYPE *CopyResource)(ID3D11DeviceContext *, ID3D11Resource *, ID3D11Resource *);
    void (STDMETHODCALLTYPE *SetResourceMinLOD)(ID3D11DeviceContext *, ID3D11Resource *, FLOAT);
    FLOAT (STDMETHODCALLTYPE *GetResourceMinLOD)(ID3D11DeviceContext *, ID3D11Resource *);
    void (STDMETHODCALLTYPE *UpdateSubresource1)(ID3D11DeviceContext1 *, ID3D11Resource *, UINT, const D3D11_BOX *, const void *, UINT, UINT, UINT);
    void (STDMETHODCALLTYPE *CopySubresourceRegion1)(ID3D11DeviceContext1 *, ID3D11Resource *, UINT, UINT, UINT, UINT, ID3D11Resource *, UINT, const D3D11_BOX *, UINT);
};
static struct texfit_context texfit_contexts[4];
static const struct texfit_context *texfit_context_of(const void *iface)
{
    const void *table = *(const void *const *)iface;
    UINT i;
    for (i = 0; i < 3 && texfit_contexts[i].table != table; i++) {}
    return &texfit_contexts[i];
}

/* A level's number in the texture that was made, FALSE when it isn't there. */
static BOOL texfit_sub(UINT cut, const D3D11_TEXTURE2D_DESC *asked, UINT *sub)
{
    const UINT level = *sub % asked->MipLevels, slice = *sub / asked->MipLevels;
    if (level < cut) return FALSE;
    *sub = level - cut + slice * (asked->MipLevels - cut);
    return TRUE;
}

static void texfit_keep(ID3D11Texture2D *texture, const D3D11_TEXTURE2D_DESC *asked, UINT levels, UINT cut)
{
    struct texfit *t = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *t);
    UINT64 saved = 0;
    UINT i, n;
    if (!t) return;
    t->iface.lpVtbl = (void *)&texfit_vtbl;
    t->refs = 1;
    t->key = (ID3D11Resource *)texture;
    t->cut = cut;
    t->asked = *asked;
    t->asked.MipLevels = levels;
    for (i = 0; i < cut; i++) saved += texfit_level_bytes(asked, i) * asked->ArraySize;
    n = texfit_bucket(texture);
    AcquireSRWLockExclusive(&texfit_lock);
    t->next = texfit_table[n];
    texfit_table[n] = t;
    InterlockedIncrement(&texfit_count);
    ReleaseSRWLockExclusive(&texfit_lock);
    ID3D11Texture2D_SetPrivateDataInterface(texture, &texfit_guid, &t->iface);
    texfit_Release(&t->iface);   /* the texture holds it now */
    {
        const LONG64 all = InterlockedExchangeAdd64(&texfit_saved, (LONG64)saved) + (LONG64)saved;
        static LONG told;   /* at 64 MB, then at every doubling */
        const LONG at = told;
        if ((all >> 26) >> at && InterlockedCompareExchange(&told, at + 1, at) == at)
            texfit_log("textures: %ld made smaller so far, %lld MB less memory (the last %ux%u as %ux%u)", texfit_count,
                       (long long)(all >> 20), asked->Width, asked->Height, asked->Width >> cut, asked->Height >> cut);
    }
}

/* The game's data without the levels that go; NULL when there was none (or no memory for the list). */
static D3D11_SUBRESOURCE_DATA *texfit_data(const D3D11_SUBRESOURCE_DATA *data, UINT levels, UINT slices, UINT cut)
{
    D3D11_SUBRESOURCE_DATA *out = data ? HeapAlloc(GetProcessHeap(), 0, (SIZE_T)(levels - cut) * slices * sizeof *out) : NULL;
    UINT s, l;
    if (out)
        for (s = 0; s < slices; s++)
            for (l = cut; l < levels; l++) out[s * (levels - cut) + l - cut] = data[s * levels + l];
    return out;
}

static void STDMETHODCALLTYPE texfit_GetDesc(ID3D11Texture2D *iface, D3D11_TEXTURE2D_DESC *out)
{
    D3D11_TEXTURE2D_DESC asked;
    UINT cut;
    texfit_real.GetDesc(iface, out);
    if (texfit_of(iface, &cut, &asked)) out->Width = asked.Width, out->Height = asked.Height, out->MipLevels = asked.MipLevels;
}
static void STDMETHODCALLTYPE texfit_GetDesc1(ID3D11Texture2D1 *iface, D3D11_TEXTURE2D_DESC1 *out)
{
    D3D11_TEXTURE2D_DESC asked;
    UINT cut;
    texfit_real.GetDesc1(iface, out);
    if (texfit_of(iface, &cut, &asked)) out->Width = asked.Width, out->Height = asked.Height, out->MipLevels = asked.MipLevels;
}

/* puts ours in a table's place, once; keeps what was there */
static void texfit_put(void *slot, void *ours, void *real)
{
    void **at = slot;
    DWORD was;
    if (*at == ours || !VirtualProtect(at, sizeof *at, PAGE_READWRITE, &was)) return;
    *(void **)real = *at;
    InterlockedExchangePointer(at, ours);
    VirtualProtect(at, sizeof *at, was, &was);
}

static void texfit_texture_table(ID3D11Texture2D *texture)
{
    ID3D11Texture2D1 *one;
    texfit_put(&((ID3D11Texture2DVtbl *)texture->lpVtbl)->GetDesc, texfit_GetDesc, &texfit_real.GetDesc);
    if (SUCCEEDED(ID3D11Texture2D_QueryInterface(texture, &IID_ID3D11Texture2D1, (void **)&one)))
    {
        texfit_put(&((ID3D11Texture2D1Vtbl *)one->lpVtbl)->GetDesc1, texfit_GetDesc1, &texfit_real.GetDesc1);
        ID3D11Texture2D1_Release(one);
    }
}

static HRESULT STDMETHODCALLTYPE texfit_CreateTexture2D(ID3D11Device *iface, const D3D11_TEXTURE2D_DESC *desc, const D3D11_SUBRESOURCE_DATA *data, ID3D11Texture2D **out)
{
    const BOOL first = texfit_enter();
    const void *pc = __builtin_return_address(0);
    const UINT limit = first && desc && out ? texfit_limit() : 0;
    UINT levels, cut = limit ? texfit_cut(desc, &levels, limit) : 0, made_cut = 0;
    D3D11_SUBRESOURCE_DATA *less = NULL;
    D3D11_TEXTURE2D_DESC small;
    HRESULT hr = E_FAIL;
    if (limit) texheld_limit(limit);
    if (cut && !(data && !(less = texfit_data(data, levels, desc->ArraySize, cut))))
    {
        small = *desc;
        small.Width >>= cut, small.Height >>= cut, small.MipLevels = levels - cut;
        if (SUCCEEDED(hr = texfit_real.CreateTexture2D(iface, &small, less, out)))
        {
            texfit_texture_table(*out);
            texfit_keep(*out, desc, levels, cut);
            made_cut = cut;
        }
        HeapFree(GetProcessHeap(), 0, less);
    }
    if (FAILED(hr)) hr = texfit_real.CreateTexture2D(iface, desc, data, out);
    if (first && desc && out && SUCCEEDED(hr) && *out) texheld_add(*out, made_cut ? &small : desc, made_cut, pc);
    else if (first && desc && out && FAILED(hr)) texheld_refused(desc, hr, pc);
    texfit_leave(first);
    return hr;
}
static HRESULT STDMETHODCALLTYPE texfit_CreateTexture2D1(ID3D11Device3 *iface, const D3D11_TEXTURE2D_DESC1 *desc, const D3D11_SUBRESOURCE_DATA *data, ID3D11Texture2D1 **out)
{
    const BOOL first = texfit_enter();
    const void *pc = __builtin_return_address(0);
    D3D11_TEXTURE2D_DESC plain = {0}, made;
    D3D11_SUBRESOURCE_DATA *less = NULL;
    HRESULT hr = E_FAIL;
    UINT levels, cut = 0, made_cut = 0;
    const UINT limit = first && desc && out ? texfit_limit() : 0;
    if (desc) memcpy(&plain, desc, sizeof plain);   /* TEXTURE2D_DESC1 is the same with TextureLayout after it */
    if (limit) texheld_limit(limit);
    if (limit && desc->TextureLayout == D3D11_TEXTURE_LAYOUT_UNDEFINED) cut = texfit_cut(&plain, &levels, limit);
    if (cut && !(data && !(less = texfit_data(data, levels, desc->ArraySize, cut))))
    {
        D3D11_TEXTURE2D_DESC1 small = *desc;
        small.Width >>= cut, small.Height >>= cut, small.MipLevels = levels - cut;
        if (SUCCEEDED(hr = texfit_real.CreateTexture2D1(iface, &small, less, out)))
        {
            texfit_texture_table((ID3D11Texture2D *)*out);
            texfit_keep((ID3D11Texture2D *)*out, &plain, levels, cut);
            memcpy(&made, &small, sizeof made);
            made_cut = cut;
        }
        HeapFree(GetProcessHeap(), 0, less);
    }
    if (FAILED(hr)) hr = texfit_real.CreateTexture2D1(iface, desc, data, out);
    if (first && desc && out && SUCCEEDED(hr) && *out) texheld_add((ID3D11Texture2D *)*out, made_cut ? &made : &plain, made_cut, pc);
    else if (first && desc && out && FAILED(hr)) texheld_refused(&plain, hr, pc);
    texfit_leave(first);
    return hr;
}

/* A view's first level and how many, of the texture that was made. Levels that aren't there show as its first. */
static void texfit_range(UINT cut, UINT *most, UINT *count)
{
    const UINT end = *count == ~0u ? ~0u : *most + *count;
    *most = *most > cut ? *most - cut : 0;
    if (end != ~0u) *count = end > cut && end - cut > *most ? end - cut - *most : 1;
}
#define TEXFIT_VIEW(d, cut)                                                                                                     \
    do {                                                                                                                        \
        switch ((d).ViewDimension)                                                                                              \
        {                                                                                                                       \
            case D3D11_SRV_DIMENSION_TEXTURE2D: texfit_range(cut, &(d).Texture2D.MostDetailedMip, &(d).Texture2D.MipLevels); break; \
            case D3D11_SRV_DIMENSION_TEXTURE2DARRAY:                                                                            \
                texfit_range(cut, &(d).Texture2DArray.MostDetailedMip, &(d).Texture2DArray.MipLevels); break;                   \
            case D3D11_SRV_DIMENSION_TEXTURECUBE: texfit_range(cut, &(d).TextureCube.MostDetailedMip, &(d).TextureCube.MipLevels); break; \
            case D3D11_SRV_DIMENSION_TEXTURECUBEARRAY:                                                                          \
                texfit_range(cut, &(d).TextureCubeArray.MostDetailedMip, &(d).TextureCubeArray.MipLevels); break;               \
            default: break;                                                                                                     \
        }                                                                                                                       \
    } while (0)

static HRESULT STDMETHODCALLTYPE texfit_CreateShaderResourceView(ID3D11Device *iface, ID3D11Resource *resource, const D3D11_SHADER_RESOURCE_VIEW_DESC *desc, ID3D11ShaderResourceView **out)
{
    const BOOL first = texfit_enter();
    D3D11_SHADER_RESOURCE_VIEW_DESC own;
    HRESULT hr;
    UINT cut;
    if (first && desc && texfit_of(resource, &cut, NULL))
    {
        own = *desc;
        TEXFIT_VIEW(own, cut);
        desc = &own;
    }
    hr = texfit_real.CreateShaderResourceView(iface, resource, desc, out);
    texfit_leave(first);
    return hr;
}
static HRESULT STDMETHODCALLTYPE texfit_CreateShaderResourceView1(ID3D11Device3 *iface, ID3D11Resource *resource, const D3D11_SHADER_RESOURCE_VIEW_DESC1 *desc, ID3D11ShaderResourceView1 **out)
{
    const BOOL first = texfit_enter();
    D3D11_SHADER_RESOURCE_VIEW_DESC1 own;
    HRESULT hr;
    UINT cut;
    if (first && desc && texfit_of(resource, &cut, NULL))
    {
        own = *desc;
        TEXFIT_VIEW(own, cut);
        desc = &own;
    }
    hr = texfit_real.CreateShaderResourceView1(iface, resource, desc, out);
    texfit_leave(first);
    return hr;
}

static void STDMETHODCALLTYPE texfit_UpdateSubresource(ID3D11DeviceContext *iface, ID3D11Resource *to, UINT sub, const D3D11_BOX *box, const void *data, UINT row, UINT depth)
{
    const BOOL first = texfit_enter();
    D3D11_TEXTURE2D_DESC asked;
    UINT cut;
    if (!first || !texfit_of(to, &cut, &asked) || texfit_sub(cut, &asked, &sub))
        texfit_context_of(iface)->UpdateSubresource(iface, to, sub, box, data, row, depth);
    texfit_leave(first);
}
static void STDMETHODCALLTYPE texfit_UpdateSubresource1(ID3D11DeviceContext1 *iface, ID3D11Resource *to, UINT sub, const D3D11_BOX *box, const void *data, UINT row, UINT depth, UINT flags)
{
    const BOOL first = texfit_enter();
    D3D11_TEXTURE2D_DESC asked;
    UINT cut;
    if (!first || !texfit_of(to, &cut, &asked) || texfit_sub(cut, &asked, &sub))
        texfit_context_of(iface)->UpdateSubresource1(iface, to, sub, box, data, row, depth, flags);
    texfit_leave(first);
}

static BOOL texfit_copy_subs(ID3D11Resource *to, UINT *to_sub, ID3D11Resource *from, UINT *from_sub)
{
    D3D11_TEXTURE2D_DESC asked;
    UINT cut;
    if (texfit_of(to, &cut, &asked) && !texfit_sub(cut, &asked, to_sub)) return FALSE;
    return !texfit_of(from, &cut, &asked) || texfit_sub(cut, &asked, from_sub);
}
static void STDMETHODCALLTYPE texfit_CopySubresourceRegion(ID3D11DeviceContext *iface, ID3D11Resource *to, UINT to_sub, UINT x, UINT y, UINT z, ID3D11Resource *from, UINT from_sub, const D3D11_BOX *box)
{
    const BOOL first = texfit_enter();
    if (!first || texfit_copy_subs(to, &to_sub, from, &from_sub))
        texfit_context_of(iface)->CopySubresourceRegion(iface, to, to_sub, x, y, z, from, from_sub, box);
    texfit_leave(first);
}
static void STDMETHODCALLTYPE texfit_CopySubresourceRegion1(ID3D11DeviceContext1 *iface, ID3D11Resource *to, UINT to_sub, UINT x, UINT y, UINT z, ID3D11Resource *from, UINT from_sub, const D3D11_BOX *box, UINT flags)
{
    const BOOL first = texfit_enter();
    if (!first || texfit_copy_subs(to, &to_sub, from, &from_sub))
        texfit_context_of(iface)->CopySubresourceRegion1(iface, to, to_sub, x, y, z, from, from_sub, box, flags);
    texfit_leave(first);
}
static void STDMETHODCALLTYPE texfit_CopyResource(ID3D11DeviceContext *iface, ID3D11Resource *to, ID3D11Resource *from)
{
    const BOOL first = texfit_enter();
    const struct texfit_context *c = texfit_context_of(iface);
    D3D11_TEXTURE2D_DESC a = {0}, b = {0};
    UINT to_cut = 0, from_cut = 0;
    const BOOL to_is = first && texfit_of(to, &to_cut, &a), from_is = first && texfit_of(from, &from_cut, &b);
    if (to_cut == from_cut) c->CopyResource(iface, to, from);
    else
    {
        /* one was made before the limit came down: level by level, what both have */
        const D3D11_TEXTURE2D_DESC *d = to_is ? &a : &b;
        UINT i;
        (void)from_is;
        for (i = 0; i < d->MipLevels * d->ArraySize; i++)
        {
            UINT to_sub = i, from_sub = i;
            if (texfit_copy_subs(to, &to_sub, from, &from_sub)) c->CopySubresourceRegion(iface, to, to_sub, 0, 0, 0, from, from_sub, NULL);
        }
    }
    texfit_leave(first);
}
static void STDMETHODCALLTYPE texfit_SetResourceMinLOD(ID3D11DeviceContext *iface, ID3D11Resource *resource, FLOAT lod)
{
    UINT cut;
    if (texfit_of(resource, &cut, NULL)) lod = lod > (FLOAT)cut ? lod - (FLOAT)cut : 0.0f;
    texfit_context_of(iface)->SetResourceMinLOD(iface, resource, lod);
}
static FLOAT STDMETHODCALLTYPE texfit_GetResourceMinLOD(ID3D11DeviceContext *iface, ID3D11Resource *resource)
{
    const FLOAT lod = texfit_context_of(iface)->GetResourceMinLOD(iface, resource);
    UINT cut;
    return texfit_of(resource, &cut, NULL) ? lod + (FLOAT)cut : lod;
}

static void texfit_context_table(ID3D11DeviceContext *context)
{
    const void *table = context->lpVtbl;
    ID3D11DeviceContextVtbl *v = (ID3D11DeviceContextVtbl *)context->lpVtbl;
    struct texfit_context *c = NULL;
    ID3D11DeviceContext1 *one;
    UINT i;
    AcquireSRWLockExclusive(&texfit_lock);
    for (i = 0; i < 3 && !c; i++)
    {
        if (texfit_contexts[i].table == table) break;
        if (!texfit_contexts[i].table) c = &texfit_contexts[i];
    }
    if (c)
    {
        /* what the hooks call is in place before the first of them is: another thread may be drawing */
        c->UpdateSubresource = v->UpdateSubresource, c->CopySubresourceRegion = v->CopySubresourceRegion;
        c->CopyResource = v->CopyResource, c->SetResourceMinLOD = v->SetResourceMinLOD, c->GetResourceMinLOD = v->GetResourceMinLOD;
        if (SUCCEEDED(ID3D11DeviceContext_QueryInterface(context, &IID_ID3D11DeviceContext1, (void **)&one)))
        {
            ID3D11DeviceContext1Vtbl *v1 = (ID3D11DeviceContext1Vtbl *)one->lpVtbl;
            if ((const void *)v1 == table)
            {
                c->UpdateSubresource1 = v1->UpdateSubresource1, c->CopySubresourceRegion1 = v1->CopySubresourceRegion1;
            }
            ID3D11DeviceContext1_Release(one);
        }
        InterlockedExchangePointer((void **)&c->table, (void *)table);
        {
            void *was;
            texfit_put(&v->UpdateSubresource, texfit_UpdateSubresource, &was);
            texfit_put(&v->CopySubresourceRegion, texfit_CopySubresourceRegion, &was);
            texfit_put(&v->CopyResource, texfit_CopyResource, &was);
            texfit_put(&v->SetResourceMinLOD, texfit_SetResourceMinLOD, &was);
            texfit_put(&v->GetResourceMinLOD, texfit_GetResourceMinLOD, &was);
            if (c->UpdateSubresource1)
            {
                ID3D11DeviceContext1Vtbl *v1 = (ID3D11DeviceContext1Vtbl *)v;
                texfit_put(&v1->UpdateSubresource1, texfit_UpdateSubresource1, &was);
                texfit_put(&v1->CopySubresourceRegion1, texfit_CopySubresourceRegion1, &was);
            }
        }
    }
    ReleaseSRWLockExclusive(&texfit_lock);
}

static HRESULT STDMETHODCALLTYPE texfit_CreateDeferredContext(ID3D11Device *iface, UINT flags, ID3D11DeviceContext **out)
{
    const HRESULT hr = texfit_real.CreateDeferredContext(iface, flags, out);
    if (SUCCEEDED(hr) && out && *out) texfit_context_table(*out);
    return hr;
}

/* For a device the game draws with: every device and context of its kind from here. */
static void texfit_install(ID3D11Device *device)
{
    static LONG done;
    ID3D11DeviceVtbl *v = (ID3D11DeviceVtbl *)device->lpVtbl;
    ID3D11DeviceContext *context = NULL;
    ID3D11Device3 *three;
    HMODULE self;

    if (InterlockedCompareExchange(&done, 1, 0)) return;
    /* The tables hold this DLL's functions from here, and cut textures objects of its own: it stays loaded for the
     * process. The OpenXR loader frees it whenever a game ends VR, and Unity 5 and 2017 end it once before they make the
     * device they play on: their first texture jumped into the freed DLL (Duck Season, /gvr 677; 1.4.2 to 1.4.4). */
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (const WCHAR *)&done, &self)) return;
    if ((texfit_inside = TlsAlloc()) == TLS_OUT_OF_INDEXES) return;
    ID3D11Device_GetImmediateContext(device, &context);
    if (!context) return;
    texfit_context_table(context);
    ID3D11DeviceContext_Release(context);
    texfit_put(&v->CreateShaderResourceView, texfit_CreateShaderResourceView, &texfit_real.CreateShaderResourceView);
    texfit_put(&v->CreateDeferredContext, texfit_CreateDeferredContext, &texfit_real.CreateDeferredContext);
    if (SUCCEEDED(ID3D11Device_QueryInterface(device, &IID_ID3D11Device3, (void **)&three)))
    {
        ID3D11Device3Vtbl *v3 = (ID3D11Device3Vtbl *)three->lpVtbl;
        texfit_put(&v3->CreateShaderResourceView1, texfit_CreateShaderResourceView1, &texfit_real.CreateShaderResourceView1);
        texfit_put(&v3->CreateTexture2D1, texfit_CreateTexture2D1, &texfit_real.CreateTexture2D1);
        ID3D11Device3_Release(three);
    }
    texfit_put(&v->CreateTexture2D, texfit_CreateTexture2D, &texfit_real.CreateTexture2D);   /* last: the others are ready */
}
#endif
