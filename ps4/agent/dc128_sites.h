/* DRIVECLUB 1.28: the places in its program where Ghost VR's code comes in, and the bytes 1.28 has there (the same in
 * the European and American copies). The payload (payload/driveclub.c) checks every one before it writes any; the
 * agent's code for each is in dc128_tramp.s, the C side in dc128.c. tools/re/dc128_check.py reads this table too.
 *
 * X(NAME, offset in the image, bytes taken, the agent's code, "the bytes there")
 * 14 bytes or more: jmp [rip] and the address, then nops. 13: mov rax, address; jmp rax, at a function's entry, where
 * rax holds nothing.
 *
 * Found by DriveClub Recomp (OverkillLabs3/driveclub-recomp 68ed163, GPL-2.0-or-later) on PC, where it runs the same
 * program.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#define DC_SITE_TABLE(X) \
  /* inside the driver's head camera update, the camera in r15: vmovdqa xmm0, [r15+0x310]; vpshufd xmm1, xmm0, 0 */ \
  X(HEAD, 0xb92420, 14, dc_head_tramp, "\xc4\xc1\x79\x6f\x87\x10\x03\x00\x00\xc5\xf9\x70\xc8\x00") \
  /* Scene::SetCamera's entry (rdi the scene, rsi its camera: world 4x4, projection 4x4, more): push rbp; mov rbp, \
   * rsp; push r15, r14, r13, r12, rbx */ \
  X(SCENE, 0x5e7a20, 13, dc_scene_tramp, "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53") \
  /* Camera::Set's entry (rdi the camera, rsi its world, rdx the projection and the six planes things are left out \
   * by): push rbp; mov rbp, rsp; push r15, r14, rbx, rax; mov r14, rdx */ \
  X(CULL, 0x72d9e0, 13, dc_cull_tramp, "\x55\x48\x89\xe5\x41\x57\x41\x56\x53\x50\x49\x89\xd6") \
  /* inside the update of the cameras fixed to the car or behind it, the camera in r12, its world at +0x10: \
   * vmovaps [r12+0x40], xmm0; mov rax, [r12]; mov rdi, r12 */ \
  X(BASE, 0xcc8a57, 14, dc_base_tramp, "\xc4\xc1\x78\x29\x44\x24\x40\x49\x8b\x04\x24\x4c\x89\xe7") \
  /* the same update calling each of its shakes (the camera in r12, the list at +0x78, the index in rbx, the world it \
   * moves in r15): mov rax, [r12+0x78]; mov rdi, [rax+rbx*8]; mov rax, [rdi]; mov rsi, r15; call [rax+0x10] */ \
  X(SHAKE, 0xcc8be2, 18, dc_shake_tramp, "\x49\x8b\x44\x24\x78\x48\x8b\x3c\xd8\x48\x8b\x07\x4c\x89\xfe\xff\x50\x10") \
  /* the entry of what gives a steering wheel its forces, once a frame for each player (esi the controller's kind, ecx \
   * the player): push rbp; mov rbp, rsp; push r15, r14, r13, r12, rbx */ \
  X(CAR, 0xd93790, 13, dc_car_tramp, "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53") \
  /* the exposure as the GPU measured it, just read (the exposure's object in r13, the value in xmm0, the number that \
   * goes with it at [rbp-0x58]): vmovss xmm1, [r13+0x68]; vmovss [rbp-0x5c], xmm1; vmovss [r13+0x6c], xmm0 */ \
  X(EXPOSURE, 0x702b37, 17, dc_exposure_tramp, "\xc4\xc1\x7a\x10\x4d\x68\xc5\xfa\x11\x4d\xa4\xc4\xc1\x7a\x11\x45\x6c") \
  /* a texture's sampler being made from its file (its filter's kind in r13b, its samples along a surface in bl): cmp bl, \
   * 2; jb +0x31; mov esi, 3; mov edx, 3 */ \
  X(SAMPLER, 0x757dbb, 15, dc_sampler_tramp, "\x80\xfb\x02\x72\x31\xbe\x03\x00\x00\x00\xba\x03\x00\x00\x00") \
  /* a view's limits for what is too small to draw, just written (at rbx+0xc and +0x10; r15b: a shadow's view): vmovss \
   * xmm0, [r14+0x40]; vmovss [rbx+0x14], xmm0; vmovss xmm0, [r14+0x44] */ \
  X(LIMITS, 0x60ffee, 17, dc_limits_tramp, "\xc4\xc1\x7a\x10\x46\x40\xc5\xfa\x11\x43\x14\xc4\xc1\x7a\x10\x46\x44") \
  /* the six views round the car that its paint and glass mirror (the engine's LightProbe, rdi), about to be asked for \
   * anew, as for every frame: mov dword [rdi+0x6538], 1 (0: nothing to draw); xor eax, eax; jmp +0x43 */ \
  X(MIRRORED, 0x5cd2ea, 14, dc_mirrored_tramp, "\xc7\x87\x38\x65\x00\x00\x01\x00\x00\x00\x31\xc0\xeb\x43")

/* Only when the game runs as on a PS4 Pro (payload/promode.c). A Pro lays out what goes with a picture (which of its
 * tiles are cleared, how deep they are) in another way than a game from 2014 reckons with, so none is made: the engine
 * has a way of its own for pictures without, clears and all, and k_dc_pro in payload/driveclub.c sends every picture
 * there. What the display needs then (its own tiling, and room for it), the memory sizes and the two shaders with the
 * screen's size in them were found by gasb07 (NeoEnabler, github.com/gasb07/NeoEnabler, GPL-3.0-only). */
#define DC_PRO_TABLE(X) \
  /* unpacking a depth picture in place (rdi the context, rsi the picture, edx: its tiles' depths are made anew too): push \
   * rbp; mov rbp, rsp; push r15, r14, r13, r12, rbx */ \
  X(UNPACK, 0x74e020, 13, dc_unpack_tramp, "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53") \
  /* a number from the game's own list of settings by its name (rsi), its memory's sizes among them: the same bytes */ \
  X(HEAPS, 0x568a30, 13, dc_heaps_tramp, "\x55\x48\x89\xe5\x41\x57\x41\x56\x41\x55\x41\x54\x53") \
  /* a picture's memory (rsi bytes, rdx alignment, rcx): mov edi, esi; mov esi, edx; mov edx, ecx; jmp +0xa325; nop */ \
  X(VRAM, 0x749810, 16, dc_vram_tramp, "\x89\xf7\x89\xd6\x89\xca\xe9\x25\xa3\x00\x00\x0f\x1f\x44\x00\x00") \
  /* the same for pictures that are drawn into: ...; mov ecx, r8d; jmp +0xa3c2 */ \
  X(VRAM2, 0x749820, 14, dc_targets_tramp, "\x89\xf7\x89\xd6\x89\xca\x44\x89\xc1\xe9\xc2\xa3\x00\x00") \
  /* the two display buffers made and about to be registered (the display in rbx): mov eax, [rbp+0x10]; mov [rbx+0x180], \
   * eax; mov [rsp], r12d; lea r15, [rbp-0x68] */ \
  X(SCREEN, 0x75f2c0, 17, dc_screen_tramp, "\x8b\x45\x10\x89\x83\x80\x01\x00\x00\x44\x89\x24\x24\x4c\x8d\x7d\x98")

enum {
#define X(name, at, len, code, bytes) DC_SITE_##name,
  DC_SITE_TABLE(X) DC_SITES, DC_SITE_AGAIN_ = DC_SITES - 1, DC_PRO_TABLE(X)
#undef X
      DC_ALL_SITES
};

/* other places read or written */
#define DC_FOV 0x12efac4u    /* float: every camera's half angle is its angle times this (0.5) */
#define DC_GAME 0x1911100u   /* the game's main object, a pointer to a pointer: on the way to the player's car */
#define DC_DRIVER_OF 0xd60700u /* a function: a player's controls -> who drives by them */
/* the classes of the cameras that go with a car (their tables of functions): the bonnet's, bumper's and dash's, and the one
 * behind the car. DC_SITE_BASE is in what every camera's update ends with: the ones beside the track and the menus' are
 * others. (DriveClub Recomp's places, src/runtime_horizon_lock.inc) */
#define DC_PAGES 0x189f8c8u /* the game's menus: what page each player sees (its own function for that is +0x281eb0) */
#define DC_SESSION 0x1911100u      /* what is played: its managers at +0x1d8 on, each at the place it is registered with */
#define DC_REPLAYER 0x490u         /* its "ReplayPlaybackManager" (registered at 0xd2d1 with 0x2b8) */
#define DC_REPLAYER_IS 0x15b33d0u  /* that one's table of functions */
#define DC_CAMERA_FIXED 0x1654250u
#define DC_CAMERA_BEHIND 0x1654ef0u
#define DC_ASPECT 0x729978u  /* float: the scene's shape and the HUD's canvas (1.7778) */
#define DC_VRAM_AT 0x753b40u /* where DC_SITE_VRAM's jump went, */
#define DC_VRAM2_AT 0x753bf0u /* and VRAM2's */
/* what the unpacking ended with: the context's own state again (three functions of the context), then the caches written
 * back for the picture (the context, the picture, 0, 0) */
#define DC_CTX_STATE_1 0x735d60u /* (context, 0) */
#define DC_CTX_STATE_2 0x74af40u
#define DC_CTX_STATE_3 0xfc14e0u
#define DC_CTX_SETTLE 0x74e6d0u
#define DC_MIRRORED_STEP 0x6538u /* what the LightProbe has to do this frame: 0 nothing, 1 all six views */
#define DC_MIRRORED_GO 0x43      /* from the end of DC_SITE_MIRRORED: where the update goes on, */
#define DC_MIRRORED_NONE 0x2c5   /* and where it ends when there is nothing to do */

/* What the payload tells the agent (the agent's g_dc). dc128_tramp.s reads `back` at DC_BACK_AT. */
#define DC_BACK_AT 32
#define DC_LOOK 2
#define DC_FLAT 4  /* a frame in the car that has no picture for the eyes is recorded, the first one after the start */
#define DC_TIMES 3 /* the GPU's clock between the game's command buffers, for the log */
struct dc_cfg {
  unsigned int on;      /* the bytes were 1.28's and the jumps are in */
  unsigned int fps60;   /* 60 frames a second: 1 Ghost VR's patches, 2 the game already had them; 0 the game's own 30 */
  unsigned int noreset; /* the reset timer is off */
  unsigned int record;  /* checks: every recentre records a whole frame of the game's (dc128_rec.h); DC_LOOK: and
                         * nothing of ours goes to the GPU */
  unsigned long base;   /* where the game's image is */
  unsigned int pro;     /* the game runs as on a PS4 Pro, and DC_PRO_TABLE's jumps are in */
  unsigned int shape;   /* what it draws then: wide | high << 16; 0: 1920x1080 */
  unsigned long back[16]; /* where each place's code goes on */
  unsigned int neo; /* what the console says inside the game, asked before anything of it is changed: DC_NEO_BASE, DC_NEO_PRO */
  unsigned int stuck; /* checks: keep the first frames, for what the graphics chip waits for when none finishes (dc128_stuck.h) */
  /* everything from args on is written once more by itself (driveclub.c dc_words) */
  /* checks: a race the game drives by itself (tools/console/dc_race.py). What the game is started with, and one word more;
   * the rain its race is to have, which its own test script can't choose. */
  unsigned long args[40];
  char word[96], rain[48];
  char size[2][20]; /* and two more for a Pro's picture: -resolutionscale and how much */
};
#define DC_NEO_BASE 1u
#define DC_NEO_PRO 2u
_Static_assert(DC_ALL_SITES <= 16 && __builtin_offsetof(struct dc_cfg, back) == DC_BACK_AT, "dc128_tramp.s");
_Static_assert(__builtin_offsetof(struct dc_cfg, neo) < __builtin_offsetof(struct dc_cfg, args) && __builtin_offsetof(struct dc_cfg, stuck) < __builtin_offsetof(struct dc_cfg, args), "dc_words");

/* A racing wheel's packets the console didn't take (the agent's g_dc_out): the payload reads them out of the game every
 * few milliseconds and sends them over USB (driveclub.c, wheel_usb.c). */
#define DC_OUT_RING 32u
#define DC_OUT_BYTES 64u
struct dc_out {
  unsigned int on;     /* packets come this way: the payload looks for the wheel */
  unsigned int wheel;  /* its vendor, and its product << 16 */
  unsigned int put;    /* packets put in, in all */
  unsigned int taken;  /* the payload's: taken out */
  unsigned int state;  /* the payload's: 0 it looks, 1 the wheel takes them, 2 it can't be reached */
  unsigned int spare;
  unsigned char len[DC_OUT_RING];
  unsigned char packet[DC_OUT_RING][DC_OUT_BYTES];
};
enum { DC_OUT_LOOKS, DC_OUT_SENDS, DC_OUT_FAILED };
