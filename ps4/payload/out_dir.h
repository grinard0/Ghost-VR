/* TGOVR's folder, shared with the Ghost VR app: out_dir.c.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* Makes dir, and opens it and what is in it to every user. 0 = a file can be made in it, else the errno. */
int out_dir_ready(const char *dir);
