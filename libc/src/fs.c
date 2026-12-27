// Lo que falta de archivos en LLVM libc 22.1.8: rewind, mknod/mknodat, mkfifo/mkfifoat, utime, utimensat, futimens,
// renameat y fstatat.

#include <fcntl.h>
#include <linux/stat.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <utime.h>

#include "internal/syscall_ret.h"

void rewind(FILE *f) {
  fseek(f, 0, SEEK_SET);
  clearerr(f);
}

int mknodat(int dirfd, const char *path, mode_t mode, dev_t dev) {
  return (int)midland_syscall(SYS_mknodat, dirfd, (long)path, mode, (long)dev, 0, 0);
}

int mknod(const char *path, mode_t mode, dev_t dev) { return mknodat(AT_FDCWD, path, mode, dev); }

// Un FIFO es un nodo S_IFIFO (POSIX lo define así). Lo pide anv (intel_measure.c).
int mkfifoat(int dirfd, const char *path, mode_t mode) {
  return mknodat(dirfd, path, (mode & 07777) | S_IFIFO, 0);
}

int mkfifo(const char *path, mode_t mode) { return mkfifoat(AT_FDCWD, path, mode); }

// dev_t con la codificación de Linux (la misma que sys/sysmacros.h).
static dev_t dev(unsigned major, unsigned minor) {
  return ((dev_t)(major & 0xfffff000u) << 32) | ((dev_t)(major & 0xfffu) << 8) |
         ((dev_t)(minor & 0xffffff00u) << 12) | (minor & 0xffu);
}

// fstatat sobre statx, como hace LLVM libc con fstat/stat/lstat (src/sys/stat/linux/
// kernel_statx.h): su struct stat no es la del kernel, así que no sirve newfstatat directo.
int fstatat(int dirfd, const char *restrict path, struct stat *restrict st, int flags) {
  struct statx sx;
  if (midland_syscall(SYS_statx, dirfd, (long)path, flags, STATX_BASIC_STATS, (long)&sx, 0) < 0)
    return -1;
  *st = (struct stat){
      .st_dev = dev(sx.stx_dev_major, sx.stx_dev_minor),
      .st_ino = sx.stx_ino,
      .st_mode = sx.stx_mode,
      .st_nlink = sx.stx_nlink,
      .st_uid = sx.stx_uid,
      .st_gid = sx.stx_gid,
      .st_rdev = dev(sx.stx_rdev_major, sx.stx_rdev_minor),
      .st_size = (off_t)sx.stx_size,
      .st_atim = {.tv_sec = sx.stx_atime.tv_sec, .tv_nsec = sx.stx_atime.tv_nsec},
      .st_mtim = {.tv_sec = sx.stx_mtime.tv_sec, .tv_nsec = sx.stx_mtime.tv_nsec},
      .st_ctim = {.tv_sec = sx.stx_ctime.tv_sec, .tv_nsec = sx.stx_ctime.tv_nsec},
      .st_blksize = sx.stx_blksize,
      .st_blocks = (blkcnt_t)sx.stx_blocks,
  };
  return 0;
}

int utimensat(int dirfd, const char *path, const struct timespec times[2], int flags) {
  if (path == nullptr) { // la syscall lo toma como futimens; la función de POSIX no
    errno = EINVAL;
    return -1;
  }
  return (int)midland_syscall(SYS_utimensat, dirfd, (long)path, (long)times, flags, 0, 0);
}

int futimens(int fd, const struct timespec times[2]) {
  return (int)midland_syscall(SYS_utimensat, fd, 0, (long)times, 0, 0, 0);
}

int renameat(int from_dir, const char *from, int to_dir, const char *to) {
  return (int)midland_syscall(SYS_renameat2, from_dir, (long)from, to_dir, (long)to, 0, 0);
}

// utime sobre utimensat: NULL es "ahora" para las dos marcas, si no, segundos exactos.
int utime(const char *path, const struct utimbuf *times) {
  struct timespec ts[2];
  if (times != nullptr) {
    ts[0] = (struct timespec){.tv_sec = times->actime, .tv_nsec = 0};
    ts[1] = (struct timespec){.tv_sec = times->modtime, .tv_nsec = 0};
  }
  return (int)midland_syscall(SYS_utimensat, AT_FDCWD, (long)path,
                              times != nullptr ? (long)ts : 0, 0, 0, 0);
}
