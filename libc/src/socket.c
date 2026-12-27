// Lo que falta de sockets en LLVM libc 22.1.8: listen, accept, accept4, connect, getsockname y getpeername.
// Envoltorios directos de las syscalls; accept y accept4 son la misma (flags = 0).

#include <sys/socket.h>
#include <sys/syscall.h>

#include "internal/syscall_ret.h"

int listen(int fd, int backlog) { return (int)midland_syscall(SYS_listen, fd, backlog, 0, 0, 0, 0); }

int accept4(int fd, struct sockaddr *restrict addr, socklen_t *restrict len, int flags) {
  return (int)midland_syscall(SYS_accept4, fd, (long)addr, (long)len, flags, 0, 0);
}

int accept(int fd, struct sockaddr *restrict addr, socklen_t *restrict len) {
  return accept4(fd, addr, len, 0);
}

int connect(int fd, const struct sockaddr *addr, socklen_t len) {
  return (int)midland_syscall(SYS_connect, fd, (long)addr, len, 0, 0, 0);
}

int getsockname(int fd, struct sockaddr *restrict addr, socklen_t *restrict len) {
  return (int)midland_syscall(SYS_getsockname, fd, (long)addr, (long)len, 0, 0, 0);
}

int getpeername(int fd, struct sockaddr *restrict addr, socklen_t *restrict len) {
  return (int)midland_syscall(SYS_getpeername, fd, (long)addr, (long)len, 0, 0, 0);
}
