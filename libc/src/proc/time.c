// usleep, clock_nanosleep y sched_getcpu.

#include <errno.h>
#include <sched.h>
#include <time.h>
#include <unistd.h>

#include <sys/syscall.h>

#include "internal/syscall_ret.h"

// A diferencia de nanosleep, clock_nanosleep sigue la convención pthread: devuelve el código de
// error positivo y no toca errno. Con TIMER_ABSTIME el kernel no escribe `rem`.
int clock_nanosleep(clockid_t clock, int flags, const struct timespec *request,
                    struct timespec *remain) {
  long r = midland_syscall6(SYS_clock_nanosleep, clock, flags, (long)request, (long)remain, 0, 0);
  return (unsigned long)r > -4096UL ? (int)-r : 0;
}

int usleep(useconds_t usec) {
  struct timespec ts = {
      .tv_sec = (time_t)(usec / 1'000'000u),
      .tv_nsec = (long)(usec % 1'000'000u) * 1000L,
  };
  // Si una señal interrumpe, nanosleep deja errno = EINTR y retorna -1: es el contrato de usleep.
  return nanosleep(&ts, nullptr);
}

int sched_getcpu(void) {
  unsigned int cpu = 0;
  if (midland_syscall(SYS_getcpu, (long)&cpu, 0, 0, 0, 0, 0) < 0)
    return -1;
  return (int)cpu;
}
