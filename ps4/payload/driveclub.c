/* DRIVECLUB 1.28 in PS VR2: the payload's part of the module (agent/dc128.c). Included by main.c after astrobot.c.
 *
 * The game's program is checked at every place that will change, then the agent is told, then the changes go in, while
 * the game is stopped at its first instruction: the jumps to the agent's code (agent/dc128_sites.h) and the few bytes
 * below. All of them or none: a copy with other bytes plays as it is, and the player is told.
 *
 * The bytes below come from the patch list DriveClub Recomp carries (OverkillLabs3/driveclub-recomp 68ed163,
 * patches/DriveClub.xml, GPL-2.0-or-later); each one's author is named.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "../agent/dc128_sites.h"
#include "wheel_usb.h"

#define DC_MODULE 1 /* agent.h MODULE_DC128 */
static uint32_t g_module; /* the module for the game this payload has now, 0: none */

/* Flat PS4 games one of the agent's modules puts into VR, and the version its addresses are for. DRIVECLUB: every
 * region of the same program. */
static const struct {
  const char *tid, *ver;
  uint32_t module;
} k_modules[] = {
    {"CUSA00003", "01.28", DC_MODULE}, {"CUSA00093", "01.28", DC_MODULE}, {"CUSA00064", "01.28", DC_MODULE},
    {"CUSA00066", "01.28", DC_MODULE}, {"CUSA00879", "01.28", DC_MODULE},
};

/* The module for this title at the version installed, 0: none. have (may be NULL): that version, "" when no module is
 * for this title at any version; want: the one it needs. */
static uint32_t module_for(const char *tid, char have[16], const char **want) {
  if (have)
    have[0] = 0;
  for (unsigned i = 0; i < sizeof k_modules / sizeof k_modules[0]; i++) {
    if (strcmp(k_modules[i].tid, tid) != 0)
      continue;
    char title[128], ver[16] = {0};
    title_name(tid, title, sizeof title, ver, sizeof ver);
    if (have)
      memcpy(have, ver, 16);
    if (want)
      *want = k_modules[i].ver;
    return strcmp(ver, k_modules[i].ver) == 0 ? k_modules[i].module : 0;
  }
  return 0;
}

struct dc_change {
  uint32_t at;
  uint8_t len;
  const char *was, *now, *what;
};
enum { DC_CH_BLUR, DC_CH_FPS, DC_CH_FEEDBACK, DC_CH_RESET, DC_CHANGES, DC_CH_HTILE = DC_CHANGES, DC_CH_CMASK, DC_CH_DISPLAY, DC_ALL_CHANGES };
static const struct dc_change k_dc_changes[DC_ALL_CHANGES] = {
    /* Kravickas: the shader the two share. The camera moves by the distance of the eyes from frame to frame, which
     * would smear the whole car. */
    [DC_CH_BLUR] = {0x6109f3, 3, "\x0f\xb6\xc0", "\x31\xc0\x90", "motion blur and depth of field off"},
    /* kalaposfos: the name of the engine's own setting for its frames a second, so the game's 30 isn't found and the
     * engine's 60 stays */
    [DC_CH_FPS] = {0x1362801, 1, "\x66", "\x67", "60 frames a second"},
    /* HeyOkay: what the renderer takes a frame's time to be for things that fade in, as at 30 (the fountains' mist) */
    [DC_CH_FEEDBACK] = {0x73a7f0, 8, "\xc5\xfa\x2c\x80\x44\x01\x00\x00", "\xb8\x02\x00\x00\x00\x90\x90\x90", "the mist's fading as at 30"},
    /* illusion: only when the player wants it */
    [DC_CH_RESET] = {0xbd4149, 7, "\x41\x88\x85\x63\x04\x00\x00", "\x90\x90\x90\x90\x90\x90\x90", "no reset to the track"},
    /* only as on a PS4 Pro (DC_PRO_TABLE): every picture is made the engine's own way for those without tables of what is
     * cleared in them and how deep their tiles are, */
    [DC_CH_HTILE] = {0x749ea8, 2, "\x74\x16", "\x90\x90", "depth pictures without their tiles' depths"},
    [DC_CH_CMASK] = {0x749c48, 6, "\x0f\x85\x93\x05\x00\x00", "\x90\x90\x90\x90\x90\x90", "pictures without their tiles' clears"},
    /* and the display's size, when it is to be larger (DC_PRO_SHAPE) */
    [DC_CH_DISPLAY] = {0x754c19, 12, "\x41\xb8\x80\x07\x00\x00\x41\xb9\x38\x04\x00\x00", "\x41\xb8\x00\x0a\x00\x00\x41\xb9\xa0\x05\x00\x00", "a display of 2560x1440"},
};
#define DC_PRO_SHAPE (2560u | 1440u << 16)
/* the game's own words for a scene of that size: it takes 1920 times this, and 9/16 of that for the height */
static const char *const k_dc_size[2] = {"-resolutionscale", "1.3333334"};
/* The other 60 fps patch (illusion's, with a changing time step) in a copy that was patched already. With both the
 * game runs at twice its speed. */
#define DC_OTHER60_AT 0xd84800
static const uint8_t k_dc_other60[5] = {0xb8, 1, 0, 0, 0};

static const struct {
  const char *name, *bytes, *code;
  uint32_t at, len;
} k_dc_sites[DC_ALL_SITES] = {
#define X(name, at, len, code, bytes) {#name, bytes, #code, at, len},
    DC_SITE_TABLE(X) DC_PRO_TABLE(X)
#undef X
};

static struct {
  int ready;                      /* the bytes were right: the changes go in at the entry point */
  int pro;                        /* the game runs as on a PS4 Pro (promode.c) */
  uint64_t lo;                    /* the agent's image in the game begins with this */
  int sites, changes;             /* how many there are then */
  uint64_t base, at;              /* the game's image, g_dc in the game */
  uint64_t out;                   /* g_dc_out in the game: a wheel's packets, 0: none */
  uint64_t code[DC_ALL_SITES];        /* the agent's code for each place, in the game */
  uint8_t change[DC_ALL_CHANGES];     /* to be written */
} g_dcp;

static int dc_same(pid_t pid, uint64_t at, const void *want, size_t len, uint8_t held[24]) {
  memset(held, 0, 24);
  return len <= 24 && kernel_proc_copyout(pid, at, held, len) == 0 && memcmp(held, want, len) == 0;
}

/* The jump to `to` over len bytes: 14 and more leave every register alone, 13 take rax (a function's entry). */
static void dc_jump(uint8_t out[24], uint32_t len, uint64_t to) {
  memset(out, 0x90, 24);
  if (len >= 14) {
    out[0] = 0xff, out[1] = 0x25, memset(out + 2, 0, 4);
    memcpy(out + 6, &to, 8);
  } else {
    out[0] = 0x48, out[1] = 0xb8;
    memcpy(out + 2, &to, 8);
    out[10] = 0xff, out[11] = 0xe0;
  }
}

/* What goes into this game when it runs as on a PS4 Pro or not; the agent's image is in it from lo on. 0: this isn't the
 * program the module is for. */
static int dc_plan(pid_t pid, uint64_t lo, int pro, struct dc_cfg *to) {
  memset(&g_dcp, 0, sizeof g_dcp);
  const uint64_t dc_va = agent_sym("g_dc");
  struct dc_cfg cfg = {0};
  uint8_t held[24];
  if (!dc_va)
    return 0;
  g_dcp.pro = pro, g_dcp.lo = lo;
  g_dcp.sites = g_dcp.pro ? DC_ALL_SITES : DC_SITES, g_dcp.changes = g_dcp.pro ? DC_ALL_CHANGES : DC_CHANGES;
  cfg.pro = (unsigned)g_dcp.pro, cfg.shape = g_dcp.pro && g_set.v[VRSET_PROMODE] >= 2 ? DC_PRO_SHAPE : 0;
  g_dcp.base = cfg.base = g_eboot_at;
  g_dcp.at = g_base + dc_va - lo;
  for (int i = 0; i < g_dcp.sites; i++) {
    const uint64_t va = agent_sym(k_dc_sites[i].code);
    if (!va || !dc_same(pid, g_dcp.base + k_dc_sites[i].at, k_dc_sites[i].bytes, k_dc_sites[i].len, held)) {
      say("driveclub: %s at 0x%x holds %02x %02x %02x %02x %02x %02x: not the 1.28 known here", k_dc_sites[i].name, k_dc_sites[i].at,
          held[0], held[1], held[2], held[3], held[4], held[5]);
      return 0;
    }
    g_dcp.code[i] = g_base + va - lo;
    cfg.back[i] = g_dcp.base + k_dc_sites[i].at + k_dc_sites[i].len;
  }
  const int sixty = g_set.v[VRSET_DRIVERATE] >= 45;
  const int other60 = dc_same(pid, g_dcp.base + DC_OTHER60_AT, k_dc_other60, sizeof k_dc_other60, held);
  for (int i = 0; i < g_dcp.changes; i++) {
    const struct dc_change *c = &k_dc_changes[i];
    const int own = dc_same(pid, g_dcp.base + c->at, c->was, c->len, held), in = !own && memcmp(held, c->now, c->len) == 0;
    if (!own && !in) {
      say("driveclub: 0x%x holds %02x %02x %02x: not the 1.28 known here (%s)", c->at, held[0], held[1], held[2], c->what);
      return 0;
    }
    if (i == DC_CH_FPS)
      cfg.fps60 = in || other60 ? 2 : 1;
    if (i == DC_CH_FPS && !sixty && cfg.fps60 == 1)
      cfg.fps60 = 0;
    if (i == DC_CH_RESET)
      cfg.noreset = in || g_set.v[VRSET_NORESET] != 0;
    g_dcp.change[i] = own && !(i == DC_CH_FPS && (other60 || !sixty)) && !(i == DC_CH_RESET && !cfg.noreset) && !(i == DC_CH_DISPLAY && !cfg.shape);
  }
  FILE *f = fopen(OUT_DIR "/dcrecord", "rb"); /* checks (dc128_rec.h): "look" in it leaves every frame as it is */
  if (f) {
    char way[32] = {0};
    const size_t n = fread(way, 1, sizeof way - 1, f);
    cfg.record = n >= 4 && memcmp(way, "look", 4) == 0 ? DC_LOOK : n >= 4 && memcmp(way, "time", 4) == 0 ? DC_TIMES : n >= 4 && memcmp(way, "flat", 4) == 0 ? DC_FLAT : memcmp(way, "stuck", 5) != 0;
    cfg.stuck = strstr(way, "stuck") != NULL; /* what the graphics chip waits for (dc128_stuck.h) */
    fclose(f);
  }
  const uint64_t out_va = agent_sym("g_dc_out");
  g_dcp.out = out_va ? g_base + out_va - lo : 0;
  cfg.on = 1;
  g_dcp.ready = 1;
  *to = cfg;
  say("driveclub: 1.28's program at 0x%lx, all %d places as known; 60 fps %s%s%s", (unsigned long)g_dcp.base, g_dcp.sites,
      cfg.fps60 == 2 ? "in the game already" : cfg.fps60 ? "goes in" : "left out, as the player wants it",
      cfg.pro ? "; as on a PS4 Pro" : "", cfg.shape ? ", 2560x1440" : "");
  return 1;
}

/* load_agent, the agent's image not in the game yet */
static void driveclub_settings(pid_t pid, uint64_t lo) {
  struct dc_cfg cfg;
  if (g_module == DC_MODULE && dc_plan(pid, lo, pro_is(pid) == 1, &cfg))
    memcpy(g_mirror + (g_dcp.at - g_base), &cfg, sizeof cfg);
}

/* The console's own word for how this game runs, asked by the agent inside it (dc128_boot), counts more than what was read
 * from outside: a game made for one way hangs the graphics processor in the other, and the console with it (12-28). 0: the
 * plan is right, or has been put right; -1: it can't be. */
static int dc_right_mode(pid_t pid) {
  uint32_t neo = 0;
  if (kernel_proc_copyout(pid, g_dcp.at + offsetof(struct dc_cfg, neo), &neo, 4) != 0 || (neo != DC_NEO_BASE && neo != DC_NEO_PRO)) {
    say("driveclub: the game doesn't say how it runs (%u)", neo);
    return -1;
  }
  const int pro = neo == DC_NEO_PRO;
  if (pro == g_dcp.pro)
    return 0;
  say("driveclub: it looked as on a %s from outside, the console says %s: planned anew", g_dcp.pro ? "PS4 Pro" : "PS4", pro ? "PS4 Pro" : "PS4");
  struct dc_cfg cfg;
  if (!dc_plan(pid, g_dcp.lo, pro, &cfg))
    return -1;
  cfg.neo = neo;
  return kernel_proc_copyin(pid, &cfg, g_dcp.at, sizeof cfg) == 0 ? 0 : -1;
}

/* the agent is in, the game's program isn't changed: it says so and takes no part */
static void dc_stay_out(pid_t pid) {
  const uint32_t off = 0;
  kernel_proc_copyin(pid, &off, g_dcp.at + offsetof(struct dc_cfg, on), 4);
}

/* More words on the game's command line. Its first instruction has that line's place in rdi: a count, then the words'
 * addresses; the game gets a copy of it with ours at the end:
 *   - the size of its picture, when that isn't the usual one (k_dc_size)
 *   - checks: one of its own test races (tools/console/dc_race.py). The first line of OUT_DIR/dcargs is the word, the
 *     second the rain. */
static void dc_words(pid_t pid, int larger) {
  FILE *f = fopen(OUT_DIR "/dcargs", "rb");
  struct dc_cfg c = {0};
  struct reg r;
  if (f) {
    if (!fgets(c.word, sizeof c.word, f))
      c.word[0] = 0;
    if (!fgets(c.rain, sizeof c.rain, f))
      c.rain[0] = 0;
    fclose(f);
    c.word[strcspn(c.word, "\r\n")] = 0, c.rain[strcspn(c.rain, "\r\n")] = 0;
    if (!c.word[0])
      c.rain[0] = 0;
  }
  if ((!c.word[0] && !larger) || pt_getregs(pid, &r) != 0 || kernel_proc_copyout(pid, (uint64_t)r.r_rdi, c.args, 34 * 8) != 0)
    return;
  uint32_t n = (uint32_t)c.args[0];
  if (n < 1 || n > 8 || c.args[n] < 0x10000) {
    say("driveclub: the game's command line isn't where it should be (%u words)", n);
    return;
  }
  for (int i = 0; larger && i < 2; i++) {
    snprintf(c.size[i], sizeof c.size[i], "%s", k_dc_size[i]);
    c.args[1 + n++] = g_dcp.at + offsetof(struct dc_cfg, size) + (size_t)i * sizeof c.size[0];
  }
  if (c.word[0])
    c.args[1 + n++] = g_dcp.at + offsetof(struct dc_cfg, word);
  c.args[0] = n, c.args[1 + n] = 0;
  const size_t from = offsetof(struct dc_cfg, args);
  if (kernel_proc_copyin(pid, (const uint8_t *)&c + from, g_dcp.at + from, sizeof c - from) != 0)
    return;
  r.r_rdi = (long)(g_dcp.at + from);
  const char *taken = pt_setregs(pid, &r) == 0 ? "asked for" : "not taken";
  if (larger)
    say("driveclub: a picture of 2560x1440: %s", taken);
  if (c.word[0])
    say("driveclub: a test race: %s%s%s (%s)", c.word, c.rain[0] ? ", rain " : "", c.rain, taken);
}

/* the agent in and the game still stopped at its entry point */
static void driveclub_patch(pid_t pid) {
  if (g_module != DC_MODULE)
    return;
  if (g_dcp.ready && dc_right_mode(pid) != 0)
    dc_stay_out(pid), g_dcp.ready = 0;
  if (!g_dcp.ready && pro_ours(pid)) { /* started as on a Pro by us, and what it needs there can't go in: it mustn't run */
    say("driveclub: closed, it can't run as on a PS4 Pro");
    pro_close(pid, g_title);
    notify("DRIVECLUB can't run as on a PS4 Pro here, so it was closed. Set Console to PS4 and start it again.");
    return;
  }
  if (!g_dcp.ready) {
    notify(g_dcp.pro ? "This copy of DRIVECLUB isn't the 1.28 Ghost VR knows. If its picture is broken, set Console to PS4 and start it again."
                     : "This copy of DRIVECLUB isn't the 1.28 Ghost VR knows, so it plays on the flat screen as usual.");
    return;
  }
  int site = 0, change = 0, bad = 0;
  uint8_t code[24];
  for (; site < g_dcp.sites && !bad; site++) {
    dc_jump(code, k_dc_sites[site].len, g_dcp.code[site]);
    bad = kernel_proc_copyin(pid, code, g_dcp.base + k_dc_sites[site].at, k_dc_sites[site].len) != 0;
  }
  for (; change < g_dcp.changes && !bad; change++)
    if (g_dcp.change[change])
      bad = kernel_proc_copyin(pid, k_dc_changes[change].now, g_dcp.base + k_dc_changes[change].at, k_dc_changes[change].len) != 0;
  if (!bad) {
    say("driveclub: the jumps and changes are in%s%s", g_dcp.change[DC_CH_FPS] ? ", 60 fps" : "",
        g_dcp.change[DC_CH_RESET] ? ", no reset to the track" : "");
    dc_words(pid, g_dcp.change[DC_CH_DISPLAY]);
    return;
  }
  say("driveclub: writing the game failed at %s: everything back as it was", change ? k_dc_changes[change - 1].what : k_dc_sites[site - 1].name);
  while (change-- > 0)
    if (g_dcp.change[change])
      kernel_proc_copyin(pid, k_dc_changes[change].was, g_dcp.base + k_dc_changes[change].at, k_dc_changes[change].len);
  while (site-- > 0)
    kernel_proc_copyin(pid, k_dc_sites[site].bytes, g_dcp.base + k_dc_sites[site].at, k_dc_sites[site].len);
  dc_stay_out(pid);
  notify("Ghost VR couldn't change DRIVECLUB this time, so it plays on the flat screen. Close it and start it again.");
}

/* the agent in through the traps: the game ran already, so its 60 fps and the jumps come too late */
static void driveclub_entry_missed(pid_t pid) {
  if (g_module != DC_MODULE || !g_dcp.ready)
    return;
  dc_stay_out(pid);
  say("driveclub: the game ran past its entry point before TGOVR stopped it: it plays as it is this time");
  notify("DRIVECLUB started before Ghost VR could stop it, so it plays on the flat screen. Close it and start it again.");
}

/* The console keeps to a PS4 game's usual clocks (clocks.c). Measured there, a full grid in heavy rain makes 50 to 54 frames
 * a second with all of this port's extras given up, and the race runs that much slower. */
static void driveclub_slow(void) {
  static int said;
  if (g_module == DC_MODULE && !said++)
    notify("This console doesn't give DRIVECLUB its higher clocks. If a race runs in slow motion, set its Frame rate to 30 a second.");
}

/* CMD_PATCH (agent.h): the module changes a few bytes of the game while it runs (the field of view). a[0] the game's
 * address, a[1] the agent's new bytes, a[2] their number, a[3] what must be there first. Only inside the game's own
 * program. 0 written, 1 other bytes there, 2 failed. */
static int64_t patch_game(pid_t pid, const volatile uint64_t *a) {
  const uint64_t at = a[0], len = a[2];
  uint8_t cur[16], want[16], now[16];
  if (!g_module || !len || len > sizeof cur || at < g_eboot_at || at - g_eboot_at > 0x8000000)
    return 2;
  if (kernel_proc_copyout(pid, at, cur, len) != 0 || kernel_proc_copyout(pid, a[3], want, len) != 0 ||
      kernel_proc_copyout(pid, a[1], now, len) != 0)
    return 2;
  if (memcmp(cur, now, len) == 0)
    return 0;
  if (memcmp(cur, want, len) != 0)
    return 1;
  return kernel_proc_copyin(pid, now, at, len) != 0 ? 2 : 0;
}

/* The wait between two looks at the agent (serve). While the console refuses a racing wheel's force packets, the agent
 * keeps them (dc128_wheel.c) and they are taken out every 4 ms, for USB. */
static void wheel_wait(pid_t pid, unsigned us) {
  static int going;
  struct dc_out o;
  if (g_module != DC_MODULE || !g_dcp.ready || !g_dcp.out ||
      kernel_proc_copyout(pid, g_dcp.out, &o, offsetof(struct dc_out, len)) != 0 || !o.on) {
    if (going)
      wheel_usb_end();
    going = 0;
    usleep(us);
    return;
  }
  going = 1;
  for (unsigned waited = 0;; waited += 4000) {
    wheel_usb_want(o.wheel);
    const unsigned state = (unsigned)wheel_usb_state();
    if (state != o.state)
      kernel_proc_copyin(pid, &state, g_dcp.out + offsetof(struct dc_out, state), 4);
    if (o.put != o.taken) {
      if (kernel_proc_copyout(pid, g_dcp.out, &o, sizeof o) != 0)
        break;
      if (o.put - o.taken > DC_OUT_RING)
        o.taken = o.put - DC_OUT_RING;
      for (; o.taken != o.put; o.taken++)
        wheel_usb_give(o.wheel, o.packet[o.taken % DC_OUT_RING], o.len[o.taken % DC_OUT_RING]);
      kernel_proc_copyin(pid, &o.taken, g_dcp.out + offsetof(struct dc_out, taken), 4);
    }
    if (waited >= us)
      return;
    usleep(4000);
    if (kernel_proc_copyout(pid, g_dcp.out, &o, offsetof(struct dc_out, len)) != 0 || !o.on)
      return;
  }
  usleep(us);
}
