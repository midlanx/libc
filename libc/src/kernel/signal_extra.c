// sigismember y sigsuspend. LLVM libc 22.1.8 no las tiene (sí sigaddset/sigdelset/sigemptyset).
//
// sigismember usa la misma convención de bits que el sigaddset de LLVM y que el kernel: la señal
// n es el bit n-1 de la palabra (n-1)/64. El test proc_extra lo
// verifica contra la máscara real del kernel (sigprocmask).
#include <errno.h>
#include <signal.h>
#include <sys/syscall.h>

#include "internal/kernel_abi.h"
#include "internal/syscall_ret.h"

int sigismember(const sigset_t *set, int signo) {
  if (signo < 1 || signo > NSIG) {
    errno = EINVAL;
    return -1;
  }
  unsigned int bit = (unsigned int)signo - 1;
  constexpr unsigned int bits = sizeof(unsigned long) * 8;
  return (int)((set->__signals[bit / bits] >> (bit % bits)) & 1UL);
}

// El kernel espera el tamaño de su sigset (MIDLAND_KERNEL_SIGSETSIZE), no el de sigset_t. rt_sigsuspend nunca vuelve con
// éxito: el resultado es siempre -1 con EINTR (una vez corrido el handler).
int sigsuspend(const sigset_t *mask) {
  return (int)midland_syscall(SYS_rt_sigsuspend, (long)mask, MIDLAND_KERNEL_SIGSETSIZE, 0, 0, 0, 0);
}
