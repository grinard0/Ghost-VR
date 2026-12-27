/* First-run preparation of the PS VR2 libraries and the GCN reprojection shader.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <sys/types.h>

#include "../../core/fw/firmware.h"

#define GCN_MAGIC 0x314e4347u /* "GCN1" */
#define GCN_MAX_DWORDS 0x1400

/* <dir>/hmd2_gcn.bin: this header, then the code */
struct gcn_file {
  unsigned magic, dwords, rsrc1_vgprs, rsrc1_sgprs;
};

/* Builds the four libraries in <dir>/libs and <dir>/hmd2_gcn.bin if they are missing, and hand
 * tracking's (optional) where the firmware has it. 0 = ready. */
int prepare(const char *dir, const struct fw_profile *fw);
int load_gcn(const char *dir, struct gcn_file *h, unsigned *code, unsigned cap);

/* The profile of a 14.xx firmware without one of its own (fwfind.h), found in this console's own libraries and in
 * the running AV control service (av_pid), and kept in <dir>/found for the next start. 0 = not such a firmware, or
 * something wasn't found (the log says what). */
const struct fw_profile *found_profile(const char *dir, unsigned version, pid_t av_pid);

/* Firmware without a complete profile: decrypts the files a profile is made from into <dir>
 * (the five libraries and the AV control service; the service comes from the running process av_pid
 * on 14.x, and on older firmware when its file can't be decrypted). A file saved at an earlier start is kept, not read again. Returns how many of the
 * six are there. */
int dump_firmware(const char *dir, unsigned version, pid_t av_pid);
/* On a firmware without hand tracking yet: saves its libSceVrHand once, decrypted, into dir.
 * 0 when saved now, 1 when it was already there, -1 when it couldn't be saved. */
int dump_hand(const char *dir);
