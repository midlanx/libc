// pthread_sigmask: rt_sigprocmask del thread que llama; devuelve el código de error.
#include <signal.h>
#include <sys/syscall.h>

#include "internal/kernel_abi.h"
#include "internal/syscall_ret.h"

// El kernel espera el tamaño de su sigset (MIDLAND_KERNEL_SIGSETSIZE), no el de sigset_t.
static_assert(sizeof(sigset_t) >= MIDLAND_KERNEL_SIGSETSIZE, "sigset_t de LLVM libc más chico que el del kernel");

int pthread_sigmask(int how, const sigset_t *restrict set, sigset_t *restrict old) {
  long r = midland_syscall6(SYS_rt_sigprocmask, how, (long)set, (long)old, MIDLAND_KERNEL_SIGSETSIZE, 0, 0);
  return r < 0 ? (int)-r : 0;
}
