/* A firmware profile worked out from the console's own files (fwfind.c), for the 14.xx firmwares nobody has sent
 * files from. Every finder wants exactly one match and refuses otherwise.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "../../core/fw/firmware.h"

/* 14.00 to 14.42: the firmwares the self-pager can read libraries on. 14.00 and 14.23 have a profile of their own. */
static inline int fw_findable(unsigned version) { return version >= 0x1400 && version <= 0x1442; }

/* p becomes version's empty profile: its name and the libraries' names, no addresses. */
void fw_find_start(struct fw_profile *p, unsigned version);
/* Each fills its part of p from a decrypted ELF. 0 = found, else -1 and *why says what wasn't. */
int fw_find_hmd2(struct fw_profile *p, const uint8_t *elf, size_t size, const char **why);
int fw_find_videoout(struct fw_profile *p, const uint8_t *elf, size_t size, const char **why);
int fw_find_av(struct fw_profile *p, const uint8_t *elf, size_t size, const char **why);

/* All that was found, as one line for the cache, and back. 0 = read, and it is p's firmware's. */
int fw_found_write(const struct fw_profile *p, char *out, size_t cap);
int fw_found_read(struct fw_profile *p, const char *text);
