/* /data/tgovr is written by two users: TGOVR (a payload, user 0) and the Ghost VR app (a title, user 1). Up to 13.60 root
 * passes every folder's mode. On 14.23 it doesn't: with the folder made first by the app (0755), TGOVR couldn't make a
 * file in it, so there was no agent.log, no library and no firmware-X.YY folder, only a notification naming a log that
 * wasn't there (Ghost-VR issue 20, a PS5 Pro). A payload may still chmod what isn't its own, so TGOVR opens the folder and
 * what is in it at each start, and makes its own files open (umask 0): the app writes a game's settings beside them.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "out_dir.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void open_up(const char *path, const struct stat *st) {
  mode_t want = S_ISDIR(st->st_mode) ? 0777 : 0666;
  if ((st->st_mode & want) != want)
    chmod(path, (st->st_mode | want) & 07777);
}

/* left: entries still to look at, so a folder full of files can't hold up the start */
static void open_tree(const char *dir, int depth, int *left) {
  DIR *d = opendir(dir);
  struct dirent *e;
  if (!d)
    return;
  while ((e = readdir(d)) != NULL && --*left > 0) {
    char path[512];
    struct stat st;
    if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") ||
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >= (int)sizeof path || lstat(path, &st) != 0 ||
        (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode)))
      continue;
    open_up(path, &st);
    if (S_ISDIR(st.st_mode) && depth > 0 && strcmp(e->d_name, "mods") != 0) /* a mod's files are only read here */
      open_tree(path, depth - 1, left);
  }
  closedir(d);
}

int out_dir_ready(const char *dir) {
  char path[256];
  struct stat st;
  int left = 4096;
  umask(0);
  mkdir(dir, 0777);
  if (stat(dir, &st) == 0)
    open_up(dir, &st);
  open_tree(dir, 2, &left); /* titles/<TITLEID>/<setting> */
  snprintf(path, sizeof path, "%s/.write", dir);
  int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  if (fd < 0)
    return errno;
  close(fd);
  unlink(path);
  return 0;
}
