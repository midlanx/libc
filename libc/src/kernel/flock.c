// flock(2): bloqueo consultivo por open file description.
#include <sys/file.h>
#include <sys/syscall.h>

#include "internal/syscall_ret.h"

int flock(int fd, int operation) {
  return (int)midland_syscall(SYS_flock, fd, operation, 0, 0, 0, 0);
}
