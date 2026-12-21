// Semáforos POSIX: contador, trywait/EAGAIN, timedwait/ETIMEDOUT/EINVAL, EOVERFLOW y un post
// desde otro thread que despierta a un waiter dormido en el futex.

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
#include <semaphore.h>
#include <time.h>

static sem_t gate;
static volatile int woke;

static void *waiter(void *) {
  if (sem_wait(&gate) == 0)
    woke = 1;
  return nullptr;
}

int main(void) {
  sem_t s;
  CHECK(sem_init(&s, 0, 2) == 0);
  int v = -1;
  CHECK(sem_getvalue(&s, &v) == 0 && v == 2);
  CHECK(sem_wait(&s) == 0);
  CHECK(sem_trywait(&s) == 0);
  errno = 0;
  CHECK(sem_trywait(&s) == -1 && errno == EAGAIN);
  CHECK(sem_getvalue(&s, &v) == 0 && v == 0);

  // timedwait: vence a los ~30 ms; con tv_nsec inválido, EINVAL.
  struct timespec t;
  clock_gettime(CLOCK_REALTIME, &t);
  struct timespec t0 = t;
  t.tv_nsec += 30'000'000L;
  if (t.tv_nsec >= 1'000'000'000L) {
    t.tv_sec++;
    t.tv_nsec -= 1'000'000'000L;
  }
  errno = 0;
  CHECK(sem_timedwait(&s, &t) == -1 && errno == ETIMEDOUT);
  struct timespec t1;
  clock_gettime(CLOCK_REALTIME, &t1);
  long ms = (t1.tv_sec - t0.tv_sec) * 1000L + (t1.tv_nsec - t0.tv_nsec) / 1'000'000L;
  CHECK(ms >= 25 && ms < 2000);
  struct timespec bad = {.tv_sec = 0, .tv_nsec = 1'000'000'000L};
  errno = 0;
  CHECK(sem_timedwait(&s, &bad) == -1 && errno == EINVAL);

  // Con valor disponible, timedwait vuelve ya.
  CHECK(sem_post(&s) == 0);
  CHECK(sem_timedwait(&s, &t) == 0);  // t ya venció, pero hay valor: gana el valor

  // Un waiter dormido, despertado por un post desde este thread.
  CHECK(sem_init(&gate, 0, 0) == 0);
  pthread_t th;
  CHECK(pthread_create(&th, nullptr, waiter, nullptr) == 0);
  struct timespec ts = {.tv_sec = 0, .tv_nsec = 50'000'000L};
  nanosleep(&ts, nullptr);
  CHECK(woke == 0);
  CHECK(sem_post(&gate) == 0);
  CHECK(pthread_join(th, nullptr) == 0);
  CHECK(woke == 1);
  CHECK(sem_getvalue(&gate, &v) == 0 && v == 0);

  // Overflow y valor inicial inválido.
  sem_t big;
  CHECK(sem_init(&big, 1, SEM_VALUE_MAX) == 0);
  errno = 0;
  CHECK(sem_post(&big) == -1 && errno == EOVERFLOW);
  errno = 0;
  CHECK(sem_init(&big, 0, (unsigned)SEM_VALUE_MAX + 1u) == -1 && errno == EINVAL);

  CHECK(sem_destroy(&s) == 0);
  puts("ok");
  return 0;
}
