// Overlay sobre el <signal.h> de LLVM libc: agrega pthread_sigmask.
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <signal.h>
#pragma clang diagnostic pop

#include "llvm-libc-types/pthread_t.h"

__BEGIN_C_DECLS

// Ver src/kernel/signal_extra.c. sigismember: 1, 0 o -1 con EINVAL.
int sigismember(const sigset_t *, int) __NOEXCEPT;
// Reemplaza la máscara y duerme hasta una señal; siempre vuelve -1 con errno EINTR.
int sigsuspend(const sigset_t *) __NOEXCEPT;
// Devuelve el código de error (0 si anduvo) y no toca errno. Ver src/kernel/pthread_kill.c.
int pthread_kill(pthread_t, int) __NOEXCEPT;

// Devuelve el código de error (0 si anduvo) y no toca errno.
int pthread_sigmask(int, const sigset_t *__restrict, sigset_t *__restrict) __NOEXCEPT;

__END_C_DECLS
