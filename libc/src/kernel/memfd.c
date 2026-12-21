// memfd_create(2): archivo anónimo en memoria. Base de la memoria compartida sin /dev/shm.
#include <sys/mman.h>
#include <sys/syscall.h>

#include "internal/syscall_ret.h"

int memfd_create(const char *name, unsigned int flags) {
  return (int)midland_syscall(SYS_memfd_create, (long)name, (long)flags, 0, 0, 0, 0);
}
