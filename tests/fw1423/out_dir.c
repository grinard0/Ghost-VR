// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// TGOVR's start as a payload, for tests/fw1423/tgovr.sh: `new DIR` is ps4/payload/out_dir.c as main() calls it,
// `old DIR` what main() did up to 1.4.14. Then the log and a library are made as TGOVR makes them.
#include "../../ps4/payload/out_dir.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int main(int argc, char **argv) {
  if (argc != 3) return 2;
  char path[1024];
  int shut = 0;
  if (!strcmp(argv[1], "new")) shut = out_dir_ready(argv[2]);
  else mkdir(argv[2], 0777);
  snprintf(path, sizeof path, "%s/profiles", argv[2]);
  mkdir(path, 0777);
  snprintf(path, sizeof path, "%s/agent.log", argv[2]);
  const int log = open(path, O_WRONLY | O_CREAT | O_APPEND, 0666);   // fopen "a"; owners.c sees this program's open only
  if (log >= 0) close(log);
  snprintf(path, sizeof path, "%s/eboot", argv[2]);
  const int made = mkdir(path, 0777) == 0 || errno == EEXIST;
  printf("shut=%d log=%d folder=%d\n", shut, log >= 0, made);
  return 0;
}
