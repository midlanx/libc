// Overlay sobre el <poll.h> de LLVM libc: ppoll.
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <poll.h>
#pragma clang diagnostic pop

#include <signal.h>
#include <time.h>

__BEGIN_C_DECLS

// poll con el tiempo en nanosegundos y otra máscara de señales mientras espera; nullptr = sin límite, y la máscara
// actual. Ver src/kernel/ppoll.c.
int ppoll(struct pollfd *, nfds_t, const struct timespec *, const sigset_t *);

__END_C_DECLS
