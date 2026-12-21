// inotify(7): un fd que entrega eventos de cambios en el sistema de archivos.
#include <sys/inotify.h>
#include <sys/syscall.h>

#include "internal/syscall_ret.h"

int inotify_init1(int flags) {
  return (int)midland_syscall(SYS_inotify_init1, flags, 0, 0, 0, 0, 0);
}

int inotify_init(void) { return inotify_init1(0); }

int inotify_add_watch(int fd, const char *path, uint32_t mask) {
  return (int)midland_syscall(SYS_inotify_add_watch, fd, (long)path, (long)mask, 0, 0, 0);
}

int inotify_rm_watch(int fd, int wd) {
  return (int)midland_syscall(SYS_inotify_rm_watch, fd, wd, 0, 0, 0, 0);
}
