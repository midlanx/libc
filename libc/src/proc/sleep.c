// sleep y clock_getres. LLVM libc 22.1.8 no las tiene (usleep sí es nuestra, en time.c).
#include <errno.h>
#include <time.h>
#include <unistd.h>

#include <sys/syscall.h>

#include "internal/syscall_ret.h"

// Si una señal corta la espera, devuelve los segundos que faltaban, redondeando al más cercano
// como glibc (para que un sleep(1) cortado casi al final no devuelva 1).
unsigned int sleep(unsigned int seconds) {
  struct timespec req = {.tv_sec = seconds, .tv_nsec = 0};
  struct timespec rem = {};
  if (nanosleep(&req, &rem) == 0)
    return 0;
  if (errno != EINTR)
    return seconds;  // no durmió: devolver todo, no 0, que significaría "completó"
  return (unsigned int)rem.tv_sec + (rem.tv_nsec >= 500'000'000L ? 1U : 0U);
}

int clock_getres(clockid_t clock, struct timespec *res) {
  return (int)midland_syscall(SYS_clock_getres, clock, (long)res, 0, 0, 0, 0);
}
