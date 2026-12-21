// eventfd(2) y los dos ayudantes de lectura/escritura de 8 bytes.
#include <errno.h>
#include <sys/eventfd.h>
#include <sys/syscall.h>

#include "internal/syscall_ret.h"

int eventfd(unsigned int initval, int flags) {
  return (int)midland_syscall(SYS_eventfd2, (long)initval, flags, 0, 0, 0, 0);
}

// El contador es siempre de 8 bytes: una lectura corta no existe, pero se chequea igual.
int eventfd_read(int fd, eventfd_t *value) {
  long r = midland_syscall(SYS_read, fd, (long)value, sizeof *value, 0, 0, 0);
  if (r < 0)
    return -1;
  if (r != (long)sizeof *value) {
    errno = EIO;
    return -1;
  }
  return 0;
}

int eventfd_write(int fd, eventfd_t value) {
  long r = midland_syscall(SYS_write, fd, (long)&value, sizeof value, 0, 0, 0);
  if (r < 0)
    return -1;
  if (r != (long)sizeof value) {
    errno = EIO;
    return -1;
  }
  return 0;
}
