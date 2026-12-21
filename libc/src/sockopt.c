// getsockopt y setsockopt. LLVM libc 22.1.8 trae socket/bind/send pero no las opciones de socket.
#include <sys/socket.h>
#include <sys/syscall.h>

#include "internal/syscall_ret.h"

int getsockopt(int fd, int level, int name, void *restrict value, socklen_t *restrict len) {
  return (int)midland_syscall(SYS_getsockopt, fd, level, name, (long)value, (long)len, 0);
}

int setsockopt(int fd, int level, int name, const void *value, socklen_t len) {
  return (int)midland_syscall(SYS_setsockopt, fd, level, name, (long)value, len, 0);
}
