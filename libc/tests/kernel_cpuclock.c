// pthread_getcpuclockid: reloj de CPU del thread propio y de otro; avanza con una espera activa.

#include <errno.h>
#include <stdio.h>

#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                        \
    }                                                                  \
  } while (0)

#include <pthread.h>
#include <time.h>
#include <unistd.h>

static long long nanos(clockid_t c) {
  struct timespec ts;
  if (clock_gettime(c, &ts) != 0)
    return -1;
  return ts.tv_sec * 1'000'000'000LL + ts.tv_nsec;
}

static void pausa_ms(long ms) {
  struct timespec ts = {.tv_sec = 0, .tv_nsec = ms * 1'000'000L};
  nanosleep(&ts, nullptr);
}

static void busy(void) {
  volatile unsigned long x = 0;
  for (unsigned long i = 0; i < 50'000'000UL; i++)
    x += i;
}

static pthread_t worker_id;
static volatile int worker_tid;
static volatile int stop;

static void *worker(void *) {
  worker_tid = gettid();
  while (!stop)
    busy();
  return nullptr;
}

#define THREAD_CPUCLOCK(tid) ((clockid_t)((~(unsigned int)(tid) << 3) | 6U))

int main(void) {
  // Thread propio.
  clockid_t self_clock;
  CHECK(pthread_getcpuclockid(pthread_self(), &self_clock) == 0);
  CHECK(self_clock == THREAD_CPUCLOCK(gettid()));
  long long a = nanos(self_clock);
  CHECK(a >= 0);
  busy();
  long long b = nanos(self_clock);
  CHECK(b > a);

  // Otro thread: el offset de ThreadAttributes::tid tiene que dar el tid real. Si un bump de
  // LLVM libc lo mueve, esta comparación falla.
  CHECK(pthread_create(&worker_id, nullptr, worker, nullptr) == 0);
  while (worker_tid == 0)
    pausa_ms(1);
  clockid_t other;
  CHECK(pthread_getcpuclockid(worker_id, &other) == 0);
  CHECK(other == THREAD_CPUCLOCK(worker_tid));
  long long w0 = nanos(other);
  pausa_ms(100);
  long long w1 = nanos(other);
  CHECK(w0 >= 0 && w1 > w0);  // el worker gira, así que su reloj de CPU avanza
  stop = 1;
  pthread_join(worker_id, nullptr);

  // Un pthread_t vacío es ESRCH y deja clockid intacto.
  pthread_t nulo = {};
  clockid_t sin_tocar = 77;
  CHECK(pthread_getcpuclockid(nulo, &sin_tocar) == ESRCH && sin_tocar == 77);
  puts("ok");
  return 0;
}
