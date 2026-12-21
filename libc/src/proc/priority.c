// getpriority y setpriority.

#include <sys/resource.h>
#include <sys/syscall.h>

#include "internal/syscall_ret.h"

// El syscall devuelve 20 - nice (para que nunca sea negativo); la libc lo convierte de vuelta.
int getpriority(int which, id_t who) {
  long r = midland_syscall(SYS_getpriority, which, (long)who, 0, 0, 0, 0);
  if (r < 0)
    return -1;
  return (int)(20 - r);
}

int setpriority(int which, id_t who, int prio) {
  return (int)midland_syscall(SYS_setpriority, which, (long)who, prio, 0, 0, 0);
}
