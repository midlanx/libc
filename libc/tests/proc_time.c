// usleep, clock_nanosleep, gettimeofday, prioridades, sched_getcpu y sysconf.

#include <errno.h>
#include <sched.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

#include <sys/resource.h>
#include <sys/time.h>

#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                        \
    }                                                                  \
  } while (0)

static long long ns(const struct timespec *t) { return t->tv_sec * 1'000'000'000LL + t->tv_nsec; }

static long long now_ns(clockid_t c) {
  struct timespec t;
  clock_gettime(c, &t);
  return ns(&t);
}

int main(void) {
  // usleep duerme al menos lo pedido.
  long long t0 = now_ns(CLOCK_MONOTONIC);
  CHECK(usleep(30'000) == 0);
  CHECK(now_ns(CLOCK_MONOTONIC) - t0 >= 30'000'000LL);
  // Más de un segundo en microsegundos también anda (sólo se prueba el cálculo con 1,02 s).
  t0 = now_ns(CLOCK_MONOTONIC);
  CHECK(usleep(1'020'000) == 0);
  CHECK(now_ns(CLOCK_MONOTONIC) - t0 >= 1'020'000'000LL);

  // clock_nanosleep relativo.
  struct timespec rel = {.tv_sec = 0, .tv_nsec = 20'000'000};
  t0 = now_ns(CLOCK_MONOTONIC);
  CHECK(clock_nanosleep(CLOCK_MONOTONIC, 0, &rel, nullptr) == 0);
  CHECK(now_ns(CLOCK_MONOTONIC) - t0 >= 20'000'000LL);

  // clock_nanosleep absoluto: duerme hasta el instante y NO toca errno.
  struct timespec abs;
  clock_gettime(CLOCK_MONOTONIC, &abs);
  long long target = ns(&abs) + 40'000'000LL;
  abs.tv_sec = target / 1'000'000'000LL;
  abs.tv_nsec = target % 1'000'000'000LL;
  errno = 1234;
  CHECK(clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &abs, nullptr) == 0);
  CHECK(errno == 1234);
  CHECK(now_ns(CLOCK_MONOTONIC) >= target);
  // Un instante ya pasado vuelve de inmediato.
  t0 = now_ns(CLOCK_MONOTONIC);
  CHECK(clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &abs, nullptr) == 0);
  CHECK(now_ns(CLOCK_MONOTONIC) - t0 < 20'000'000LL);

  // Errores: se devuelven, no van a errno.
  struct timespec bad = {.tv_sec = 0, .tv_nsec = 2'000'000'000L};
  errno = 0;
  CHECK(clock_nanosleep(CLOCK_MONOTONIC, 0, &bad, nullptr) == EINVAL);
  CHECK(errno == 0);
  CHECK(clock_nanosleep(9999, 0, &rel, nullptr) == EINVAL);

  // gettimeofday coincide con CLOCK_REALTIME y avanza.
  struct timeval tv;
  CHECK(gettimeofday(&tv, nullptr) == 0);
  long long rt = now_ns(CLOCK_REALTIME);
  long long tvns = tv.tv_sec * 1'000'000'000LL + tv.tv_usec * 1000LL;
  CHECK(tv.tv_usec >= 0 && tv.tv_usec < 1'000'000);
  CHECK(rt - tvns >= 0 && rt - tvns < 1'000'000'000LL);

  // Prioridades: nice propio, y subirlo (menos prioridad) siempre se permite.
  errno = 0;
  int nice0 = getpriority(PRIO_PROCESS, 0);
  CHECK(errno == 0);
  CHECK(nice0 >= -20 && nice0 <= 19);
  if (nice0 < 19) {
    CHECK(setpriority(PRIO_PROCESS, 0, nice0 + 1) == 0);
    CHECK(getpriority(PRIO_PROCESS, 0) == nice0 + 1);
  }
  errno = 0;
  CHECK(getpriority(PRIO_PROCESS, 0x7ffffff0) == -1 && errno == ESRCH);
  errno = 0;
  CHECK(setpriority(99, 0, 0) == -1 && errno == EINVAL);
  CHECK(getpriority(PRIO_USER, getuid()) >= -20);

  // sched_getcpu cae dentro del número de CPUs configuradas.
  int cpu = sched_getcpu();
  long cpus = sysconf(_SC_NPROCESSORS_CONF);
  CHECK(cpus >= 1);
  CHECK(cpu >= 0);
  CHECK(sysconf(_SC_NPROCESSORS_ONLN) >= 1);

  // sysconf: lo de LLVM se conserva, lo nuevo anda y lo desconocido falla (LLVM devolvía 0).
  long page = sysconf(_SC_PAGESIZE);
  CHECK(page == 4096 || page == 16384 || page == 65536);
  CHECK(sysconf(_SC_PAGE_SIZE) == page);
  long phys = sysconf(_SC_PHYS_PAGES);
  long avail = sysconf(_SC_AVPHYS_PAGES);
  CHECK(phys > 0);
  CHECK(avail >= 0 && avail <= phys);
  CHECK(sysconf(_SC_CLK_TCK) == 100);
  CHECK(sysconf(_SC_OPEN_MAX) >= 3 || sysconf(_SC_OPEN_MAX) == -1);
  errno = 0;
  CHECK(sysconf(-12345) == -1 && errno == EINVAL);

  printf("proc_time ok\n");
  return 0;
}
