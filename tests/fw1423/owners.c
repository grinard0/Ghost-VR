// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A 14.23 console's owners of /data, on the Mac (tests/fw1423/run.sh). Ghost VR, gv-tool and a game's tile
// share files there as three users, and on 14.23 nobody is root for the others:
//   app   Ghost VR (a title, user 1).
//   tool  gv-tool and the other payloads (user 0, but without the override root has elsewhere): reads and
//         writes by the mode bits like anyone else, and may chmod and chown anything. Seen on the console
//         12-24: gv-tool's copy into a 755 folder the app made was refused (EACCES), and ftpsrv's
//         SITE CHMOD 777 of such a folder worked.
//   game  a tile: GV_GAME_USER=1 runs it as the app's user, 2 (the default) as a user of its own.
// A file's owner is its xattr gv.owner; one without (FTP's, the unpacker's, the test's own) is a payload's.
// Only paths under GV_OWNER_ROOT are checked; each refusal is appended to GV_OWNER_LOG. Owners' groups
// are not modelled: a user who doesn't own a file gets its "other" bits.
// The umask: "the console starts titles with umask 0" (prospero-win wine64_main.c, which sets its private 077
// only in per-game mode, never in a Ghost VR tile), so the app and a game get 0; a payload's isn't known, so it
// gets 022, the worst case for what it makes. GV_UMASK (octal) sets another.
#define _DARWIN_C_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>

#define OWNER_ATTR "gv.owner"

static const char *who;          // app | tool | game, or NULL: no rules in this process
static char root[1024];
static size_t root_len;
static unsigned my_user, game_user = 2;

static unsigned user_of(const char *name) {
  if (!strcmp(name, "app")) return 1;
  if (!strcmp(name, "game")) return game_user;
  return 0;
}

__attribute__((constructor)) static void start(void) {
  const char *name = getenv("GV_OWNER"), *top = getenv("GV_OWNER_ROOT"), *game = getenv("GV_GAME_USER");
  if (!name || !top || !realpath(top, root)) return;
  if (strcmp(name, "app") && strcmp(name, "tool") && strcmp(name, "game")) return;
  if (game && *game) game_user = (unsigned)atoi(game);
  who = name;
  root_len = strlen(root);
  my_user = user_of(name);
  const char *mask = getenv("GV_UMASK");
  umask(mask && *mask ? (mode_t)strtol(mask, NULL, 8) : !strcmp(name, "tool") ? 022 : 0);
}

static int full_path(const char *path, char *out, size_t size) {
  if (!path) return 0;
  if (path[0] == '/') snprintf(out, size, "%s", path);
  else {
    char here[1024];
    if (!getcwd(here, sizeof here)) return 0;
    snprintf(out, size, "%s/%s", here, path);
  }
  return 1;
}

// The path, full, when the rules apply to it.
static int ruled(const char *path, char *out, size_t size) {
  if (!who || !full_path(path, out, size)) return 0;
  return !strncmp(out, root, root_len) && (out[root_len] == '/' || !out[root_len]);
}

static void refused(const char *call, const char *path, const char *why) {
  const char *log = getenv("GV_OWNER_LOG");
  FILE *file = log ? fopen(log, "a") : NULL;
  if (!file) return;
  fprintf(file, "%s %s %s: %s\n", who, call, path + root_len, why);
  fclose(file);
}

static unsigned owner_of(const char *path) {
  char name[16] = {0};
  const ssize_t got = getxattr(path, OWNER_ATTR, name, sizeof name - 1, 0, XATTR_NOFOLLOW);
  return got > 0 ? user_of(name) : 0;
}

static void own(const char *path) { setxattr(path, OWNER_ATTR, who, strlen(who), 0, XATTR_NOFOLLOW); }

// 4 read, 2 write, 1 search/execute, for this process's user; 1 when the path isn't there or a file stands for a
// folder on the way (the call says so: ENOENT, ENOTDIR).
static int may(const char *path, int want, char *why, size_t size) {
  struct stat st;
  if (lstat(path, &st) != 0) return 1;
  if (want == 1 && !S_ISDIR(st.st_mode)) return 1;
  const unsigned owner = owner_of(path);
  const int bits = owner == my_user ? (st.st_mode >> 6) & 7 : st.st_mode & 7;
  if ((bits & want) == want) return 1;
  snprintf(why, size, "%s %04o of %s needs %s%s%s", S_ISDIR(st.st_mode) ? "folder" : "file", st.st_mode & 07777,
           owner == 1 ? (game_user == 1 ? "user 1" : "app") : owner == 0 ? "payload" : "game",
           want & 4 ? "r" : "", want & 2 ? "w" : "", want & 1 ? "x" : "");
  return 0;
}

// Every folder above the path, below the root, must let this user through.
static int reach(const char *path, char *why, size_t size) {
  char walk[1024];
  snprintf(walk, sizeof walk, "%s", path);
  for (char *slash = walk + root_len + 1; (slash = strchr(slash, '/')); slash++) {
    *slash = 0;
    const int ok = may(walk, 1, why, size);
    if (!ok) { size_t used = strlen(why); snprintf(why + used, size - used, " (%s)", walk + root_len); }
    *slash = '/';
    if (!ok) return 0;
  }
  return 1;
}

static void parent_of(const char *path, char *out, size_t size) {
  snprintf(out, size, "%s", path);
  char *slash = strrchr(out, '/');
  if (slash && slash != out) *slash = 0;
}

// Making or taking away a name in the path's folder: write and search there.
static int in_folder(const char *call, const char *path) {
  char parent[1024], why[256];
  parent_of(path, parent, sizeof parent);
  if (reach(path, why, sizeof why) && may(parent, 3, why, sizeof why)) return 1;
  refused(call, path, why);
  errno = EACCES;
  return 0;
}

static int checked(const char *call, const char *path, int want) {
  char why[256];
  if (reach(path, why, sizeof why) && may(path, want, why, sizeof why)) return 1;
  refused(call, path, why);
  errno = EACCES;
  return 0;
}

// --- the calls ----------------------------------------------------------------------------------

static int my_open(const char *path, int flags, ...) {
  va_list args;
  va_start(args, flags);
  const int mode = (flags & O_CREAT) ? va_arg(args, int) : 0;
  va_end(args);
  char full[1024];
  if (!ruled(path, full, sizeof full)) return open(path, flags, mode);
  struct stat st;
  const int there = lstat(full, &st) == 0;
  if (there) {
    if ((flags & O_CREAT) && (flags & O_EXCL)) return open(path, flags, mode);
    const int access = flags & O_ACCMODE;
    int want = access == O_RDONLY ? 4 : access == O_WRONLY ? 2 : 6;
    if (flags & O_TRUNC) want |= 2;
    if (!checked("open", full, want)) return -1;
    return open(path, flags, mode);
  }
  if (!(flags & O_CREAT)) return open(path, flags, mode);
  if (!in_folder("create", full)) return -1;
  const int fd = open(path, flags, mode);
  if (fd >= 0) own(full);
  return fd;
}

static int my_openat(int dirfd, const char *path, int flags, ...) {
  va_list args;
  va_start(args, flags);
  const int mode = (flags & O_CREAT) ? va_arg(args, int) : 0;
  va_end(args);
  if (dirfd == AT_FDCWD || (path && path[0] == '/')) return my_open(path, flags, mode);
  return openat(dirfd, path, flags, mode);
}

static FILE *my_fopen(const char *path, const char *how) {
  char full[1024];
  if (ruled(path, full, sizeof full)) {
    struct stat st;
    const int writes = strpbrk(how, "wa+") != NULL, reads = how[0] == 'r' || strchr(how, '+');
    if (lstat(full, &st) == 0) {
      if (!checked("fopen", full, (reads ? 4 : 0) | (writes ? 2 : 0))) return NULL;
    } else if (how[0] != 'r') {
      if (!in_folder("fopen", full)) return NULL;
      FILE *file = fopen(path, how);
      if (file) own(full);
      return file;
    }
  }
  return fopen(path, how);
}

static int my_access(const char *path, int mode) {
  char full[1024];
  if (ruled(path, full, sizeof full) && mode != F_OK) {
    char why[256];
    const int want = (mode & R_OK ? 4 : 0) | (mode & W_OK ? 2 : 0) | (mode & X_OK ? 1 : 0);
    if (!reach(full, why, sizeof why) || !may(full, want, why, sizeof why)) { errno = EACCES; return -1; }
  }
  return access(path, mode);
}

static int my_mkdir(const char *path, mode_t mode) {
  char full[1024];
  struct stat st;
  if (!ruled(path, full, sizeof full) || lstat(full, &st) == 0) return mkdir(path, mode);
  if (!in_folder("mkdir", full)) return -1;
  const int status = mkdir(path, mode);
  if (status == 0) own(full);
  return status;
}

static int my_unlink(const char *path) {
  char full[1024];
  if (ruled(path, full, sizeof full) && !in_folder("unlink", full)) return -1;
  return unlink(path);
}

static int my_rmdir(const char *path) {
  char full[1024];
  if (ruled(path, full, sizeof full) && !in_folder("rmdir", full)) return -1;
  return rmdir(path);
}

static int my_rename(const char *from, const char *to) {
  char a[1024], b[1024];
  const int ra = ruled(from, a, sizeof a), rb = ruled(to, b, sizeof b);
  if (ra && !in_folder("rename from", a)) return -1;
  if (rb && !in_folder("rename to", b)) return -1;
  // A folder moved to another folder gets a new "..": FreeBSD asks for write on the folder itself.
  struct stat st;
  char pa[1024], pb[1024];
  if (ra && rb && lstat(a, &st) == 0 && S_ISDIR(st.st_mode)) {
    parent_of(a, pa, sizeof pa);
    parent_of(b, pb, sizeof pb);
    if (strcmp(pa, pb) && !checked("rename folder", a, 2)) return -1;
  }
  return rename(from, to);
}

static int may_change(const char *call, const char *full) {
  if (my_user == 0 && !strcmp(who, "tool")) return 1;
  if (owner_of(full) == my_user) return 1;
  refused(call, full, "not the owner");
  errno = EPERM;
  return 0;
}

static int my_chmod(const char *path, mode_t mode) {
  char full[1024];
  struct stat st;
  if (ruled(path, full, sizeof full) && lstat(full, &st) == 0 && !may_change("chmod", full)) return -1;
  return chmod(path, mode);
}

static int my_fchmod(int fd, mode_t mode) {
  char path[1024], full[1024];
  if (fcntl(fd, F_GETPATH, path) == 0 && ruled(path, full, sizeof full) && !may_change("fchmod", full)) return -1;
  return fchmod(fd, mode);
}

static int my_chown(const char *path, uid_t uid, gid_t gid) {
  char full[1024];
  if (ruled(path, full, sizeof full)) {
    if (strcmp(who, "tool")) { refused("chown", full, "only a payload may"); errno = EPERM; return -1; }
    char name[8];
    snprintf(name, sizeof name, "%s", uid == 1 ? "app" : uid == 0 ? "tool" : "game");
    return setxattr(full, OWNER_ATTR, name, strlen(name), 0, XATTR_NOFOLLOW);
  }
  return chown(path, uid, gid);
}

static DIR *my_opendir(const char *path) {
  char full[1024];
  if (ruled(path, full, sizeof full) && !checked("opendir", full, 5)) return NULL;
  return opendir(path);
}

static int my_scandir(const char *path, struct dirent ***list, int (*select)(const struct dirent *),
                      int (*compare)(const struct dirent **, const struct dirent **)) {
  char full[1024];
  if (ruled(path, full, sizeof full) && !checked("scandir", full, 5)) return -1;
  return scandir(path, list, select, compare);
}

#define INTERPOSE(mine, theirs) \
  __attribute__((used)) static const struct { const void *replacement, *replacee; } interpose_##theirs \
  __attribute__((section("__DATA,__interpose"))) = {(const void *)(mine), (const void *)(theirs)}

INTERPOSE(my_open, open);
INTERPOSE(my_openat, openat);
INTERPOSE(my_fopen, fopen);
INTERPOSE(my_access, access);
INTERPOSE(my_mkdir, mkdir);
INTERPOSE(my_unlink, unlink);
INTERPOSE(my_rmdir, rmdir);
INTERPOSE(my_rename, rename);
INTERPOSE(my_chmod, chmod);
INTERPOSE(my_fchmod, fchmod);
INTERPOSE(my_chown, chown);
INTERPOSE(my_opendir, opendir);
INTERPOSE(my_scandir, scandir);
