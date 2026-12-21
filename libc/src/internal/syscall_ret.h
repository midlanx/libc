// Convención POSIX de retorno para envoltorios de syscalls: -1 y errno, en vez del -errno crudo
// del kernel. Toda función pública que no sea pthread_* (ésas devuelven el código de error)
// pasa su syscall por acá.
#pragma once

#include <errno.h>

#include "arch/x86_64/syscall.h"
#include "internal/kernel_abi.h"

// El kernel nunca devuelve como éxito un valor entre -MAX_ERRNO y -1.
static inline long midland_syscall_ret(long r) {
  if ((unsigned long)r >= -(unsigned long)MIDLAND_MAX_ERRNO) {
    errno = (int)-r;
    return -1;
  }
  return r;
}

static inline long midland_syscall(long n, long a1, long a2, long a3, long a4, long a5, long a6) {
  return midland_syscall_ret(midland_syscall6(n, a1, a2, a3, a4, a5, a6));
}
