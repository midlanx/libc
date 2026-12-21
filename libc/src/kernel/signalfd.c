// signalfd(2). LLVM libc 22.1.8 no la tiene.
//
// Va por signalfd4 (con flags). El kernel espera el tamaño de SU sigset (8 bytes en x86_64), no
// el de sigset_t; el de LLVM libc es de 8 bytes también (NSIG 64 / 64 bits por palabra), pero se
// pasa MIDLAND_KERNEL_SIGSETSIZE y un static_assert avisa si algún día cambia.
#include <signal.h>
#include <sys/signalfd.h>
#include <sys/syscall.h>

#include "internal/kernel_abi.h"
#include "internal/syscall_ret.h"

static_assert(sizeof(sigset_t) == MIDLAND_KERNEL_SIGSETSIZE, "sigset_t de LLVM libc distinto del sigset del kernel");

int signalfd(int fd, const sigset_t *mask, int flags) {
  return (int)midland_syscall(SYS_signalfd4, fd, (long)mask, MIDLAND_KERNEL_SIGSETSIZE, flags, 0, 0);
}
