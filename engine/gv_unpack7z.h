/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * A 7z archive unpacked as it is read, in gv-tool's own process (gv_unpack7z.c, verb "unpack7z").
 */
#ifndef GV_UNPACK7Z_H
#define GV_UNPACK7Z_H

#include <stddef.h>
#include <sys/types.h>

typedef struct {
  int (*make_folder)(const char *path, mode_t mode);   // mkdir, with gv-tool's way past another user's folder
  int (*create_part)(const char *path, mode_t mode);   // open for writing, new, the same way
  void (*progress)(unsigned long long done, unsigned long long total);
} GvUnpack7zHow;

typedef struct {
  unsigned long long files, bytes;   // what was written
  unsigned long long memory;         // the most the decoders held at once: dictionaries and buffers
} GvUnpack7zDone;

/* Every file of `from` into the folder `to` (made if missing). 0, or -1 with `error` set. `limit` caps the unpacked
 * total, checked before anything is written. */
int gv_unpack7z(const char *from, const char *to, unsigned long long limit, const GvUnpack7zHow *how, GvUnpack7zDone *done,
                char *error, size_t error_size);

#endif
