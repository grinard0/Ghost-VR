/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 theghostonline */
/* What a Serious Engine game gets from the AMD GPU Services library beside it (Bin/x64/amd_ags_x64.dll), asked as the
 * game asks: agsInit with no configuration, AGS 5.0's GPU info. On the console the game's own copy (AGS 5.0.x, 107520
 * bytes) found no AMD Windows driver ('Failed to load module L"atiadlxx.dll"; status=c0000135') and the game logged
 * "AMD AGS initialization failed: Failed initializing AGS context (error: 4)" (AGS_ERROR_MISSING_DLL), then
 * "Driver version: 1003 (required: 1100)" and its "Display driver is too old" box (reports 570 651 762 767 768).
 * Prints one line: agsInit=<code> version=<a.b.c> driver=<driverVersion> radeon=<radeonSoftwareVersion> devices=<n>. */
#include <stdio.h>
#include <windows.h>

typedef struct {
    int agsVersionMajor, agsVersionMinor, agsVersionPatch, isWACKCompliant;
    const char *driverVersion, *radeonSoftwareVersion;
    int numDevices;
    void *devices;
} GpuInfo50;   /* AGS 5.0.x's AGSGPUInfo (AGS_SDK v5.0.6 ags_lib/inc/amd_ags.h) */

typedef int (__cdecl *Init)(void **context, const void *config, GpuInfo50 *info);
typedef int (__cdecl *DeInit)(void *context);

int main(void)
{
    HMODULE ags = LoadLibraryA("amd_ags_x64.dll");
    char path[MAX_PATH] = "";
    GpuInfo50 info;
    void *context = NULL;
    Init init;
    DeInit deinit;
    int rc;

    if (!ags) { printf("load=%lu\n", GetLastError()); return 2; }
    GetModuleFileNameA(ags, path, sizeof(path));
    init = (Init)GetProcAddress(ags, "agsInit");
    deinit = (DeInit)GetProcAddress(ags, "agsDeInit");
    if (!init) { printf("no agsInit in %s\n", path); return 2; }
    memset(&info, 0, sizeof(info));
    rc = init(&context, NULL, &info);
    printf("agsInit=%d version=%d.%d.%d driver=%s radeon=%s devices=%d from=%s\n", rc, info.agsVersionMajor, info.agsVersionMinor,
           info.agsVersionPatch, info.driverVersion ? info.driverVersion : "-", info.radeonSoftwareVersion ? info.radeonSoftwareVersion : "-",
           info.numDevices, path);
    if (!rc && context && deinit) deinit(context);
    return 0;
}
