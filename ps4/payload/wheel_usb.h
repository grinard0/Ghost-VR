/* Force packets to a racing wheel over USB, for a console that doesn't take them from the game (wheel_usb.c).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>

#define WHEEL_PACKET 64 /* bytes: an interrupt transfer's most */
enum { WHEEL_LOOKS, WHEEL_SENDS, WHEEL_FAILED };

/* One packet, its report's number first, for the wheel of maker | model << 16 (0: whichever is there). Never waits: a
 * thread of this file's sends them, started by the first one. */
void wheel_usb_give(uint32_t wheel, const uint8_t *packet, unsigned len);
/* The packets come soon: look for the wheel already. */
void wheel_usb_want(uint32_t wheel);
int wheel_usb_state(void);
/* The game is gone, or it gets its forces through the console again: the wheel is let go, with no force left on it. */
void wheel_usb_end(void);
