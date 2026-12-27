// ppoll(2). La syscall escribe en el tiempo lo que faltó; la función de POSIX no lo toca: va una copia.

#include <poll.h>
#include <sys/syscall.h>

#include "internal/kernel_abi.h"
#include "internal/syscall_ret.h"

int ppoll(struct pollfd *fds, nfds_t n, const struct timespec *timeout, const sigset_t *mask) {
  struct timespec left;
  if (timeout != nullptr)
    left = *timeout;
  return (int)midland_syscall(SYS_ppoll, (long)fds, (long)n, timeout != nullptr ? (long)&left : 0, (long)mask,
                              MIDLAND_KERNEL_SIGSETSIZE, 0);
}
