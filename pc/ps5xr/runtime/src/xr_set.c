/* The game's own VR settings (xr_set.h, core/vrset.h): /data/ghostvr/games/<TITLE>/vr.ini, written by the game's
 * page in Ghost VR. The title ID comes from the kernel, as the tile's shell asks for it (one shell serves every
 * tile). ps5xr.ini's or the environment's `vr_dir` names another folder (the Mac's tests); with neither, every
 * setting is at its default and nothing is read or written.
 *
 * The file is looked at once a second, so a change on the page or over FTP shows in the running game. Settings that
 * aren't the defaults are on trial until VRSET_PROVEN frames went to the headset with them (core/vrset_file.h).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "xr_set.h"

#include <string.h>

#include "xr_internal.h"

#define VRF_SAY(...) XRLOG(__VA_ARGS__)
#include "vrset_file.h"

#define SET_LOOK_US 1000000u

static struct {
    bool started;
    bool early;        /* opened, and on trial, before the output started (set_early) */
    vrset_file f;
    uint32_t frames;
    uint64_t looked_us;
    bool trying;       /* the menu in the headset is open with changes (set_try) */
    float tried[VRSET_N];
    vrf_btn btn;
    btn_map map[2];    /* the one in force and the one before, which a controller being read may still look at */
    int map_at;
} S;

static void look_buttons(void)
{
    if (!vrf_buttons(&S.f, &S.btn))
        return;
    S.map[S.map_at ^ 1] = S.btn.map;
    __atomic_store_n(&S.map_at, S.map_at ^ 1, __ATOMIC_RELEASE);
}

#if !defined(__APPLE__) && !defined(__linux__)
int sceKernelGetAppInfo(int pid, void *info);
#endif

/* This process's title ID from the kernel's record of it (vrf_title_id). rc: the call's answer, -1 where there is none. */
static bool title_id(char out[16], int *rc)
{
    *rc = -1;
    out[0] = 0;
#if !defined(__APPLE__) && !defined(__linux__)
    uint8_t info[0x500]; /* the kernel writes less; prospero-win leaves it this much */
    memset(info, 0, sizeof info);
    if ((*rc = sceKernelGetAppInfo(getpid(), info)) != 0)
        return false;
    return vrf_title_id(info, sizeof info, out);
#else
    return false;
#endif
}

static void set_open(void)
{
    char dir[64], id[16];
    int rc = 0;
    const char *at = cfg_str("vr_dir", NULL);
    memset(&S, 0, sizeof S);
    if ((!at || !*at) && title_id(id, &rc)) {
        snprintf(dir, sizeof dir, "/data/ghostvr/games/%s", id);
        at = dir;
    } else if (!at || !*at) {
        XRLOG("settings: no folder for this game's (no vr_dir, and the kernel's record of this process, rc 0x%08x, names no "
              "title): all as they come, the game page's aren't read", (unsigned)rc);
    }
    vrf_open(&S.f, at, VRSET_PC, NULL);
    /* the game's own engine has its Graphics settings from its start (the app writes them for UEVR and Unreal), so they
     * are on trial from here too */
    for (int i = 0; i < VRSET_N; i++)
        if (vrset_defs[i].page == VRP_GRAPHICS && S.f.v[i] != vrset_defs[i].def)
            vrf_on(&S.f);
}

/* What a game is offered when it makes its instance (quad views) is settled long before the output starts. A setting
 * used that early is on trial from then on, so a game it breaks at once is let off too. */
float set_early(int id)
{
    if (!S.started && !S.early) {
        set_open();
        S.early = true;
    }
    if (!S.started && S.f.v[id] != vrset_defs[id].def)
        vrf_on(&S.f);
    return S.f.v[id];
}

void set_start(void)
{
    if (!S.early)
        set_open();
    S.early = false;
    vrf_on(&S.f);
    look_buttons();
    S.started = true;
}

bool set_poll(uint64_t now_us)
{
    if (!S.started || now_us - S.looked_us < SET_LOOK_US)
        return false;
    S.looked_us = now_us;
    look_buttons();
    if (!vrf_poll(&S.f))
        return false;
    S.frames = 0;
    vrf_on(&S.f);
    return true;
}

void set_frame(void)
{
    if (S.f.trial && ++S.frames >= VRSET_PROVEN)
        vrf_proven(&S.f);
}

void set_stop(void)
{
    vrf_over(&S.f, 0);
    S.early = false; /* (an instance that ended without a session) */
}

/* Before the output starts everything is as it comes. Never by way of S.f.v: xrCreateInstance has the player's settings
 * in there already (set_early), and a game that reads its controllers before its picture starts wiped them for the
 * whole run (RESIDENT EVIL 7's Turbo, 12-28). */
const float *set_values(void)
{
    static float plain[VRSET_N];
    if (!S.started) {
        vrset_defaults(plain);
        return plain;
    }
    return S.trying ? S.tried : S.f.v;
}

const btn_map *set_buttons(void)
{
    if (!S.started && !S.btn.read)
        btn_plain(&S.map[0]), btn_plain(&S.map[1]), S.btn.read = 1;
    return &S.map[__atomic_load_n(&S.map_at, __ATOMIC_ACQUIRE)];
}

float set_value(int id) { return S.started ? set_values()[id] : vrset_defs[id].def; }

void set_try(const float *v)
{
    S.trying = S.started && v;
    if (S.trying)
        memcpy(S.tried, v, sizeof S.tried);
}

int set_save(const float v[VRSET_N])
{
    set_try(NULL);
    if (!S.started)
        return -1;
    const int rc = vrf_save(&S.f, v);
    if (rc == 0 && vrf_poll(&S.f)) { /* read back as any change of the file, and on trial like one */
        S.frames = 0;
        vrf_on(&S.f);
    } else if (rc != 0) {
        memcpy(S.f.v, v, sizeof S.f.v);
    }
    return rc;
}
