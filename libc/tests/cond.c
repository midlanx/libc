// pthread_cond_* sobre futex: timeout en los dos relojes, productor/consumidor y broadcast.

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <time.h>

#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                        \
    }                                                                  \
  } while (0)

static long long ns_since(clockid_t clock, const struct timespec *t0) {
  struct timespec t;
  clock_gettime(clock, &t);
  return (t.tv_sec - t0->tv_sec) * 1'000'000'000LL + (t.tv_nsec - t0->tv_nsec);
}

static struct timespec deadline(clockid_t clock, long ms) {
  struct timespec t;
  clock_gettime(clock, &t);
  t.tv_nsec += ms * 1'000'000L;
  t.tv_sec += t.tv_nsec / 1'000'000'000L;
  t.tv_nsec %= 1'000'000'000L;
  return t;
}

// Sin nadie que avise, timedwait tiene que volver con ETIMEDOUT y no antes del deadline.
static int timeout_on(clockid_t clock) {
  pthread_condattr_t attr;
  pthread_condattr_init(&attr);
  pthread_condattr_setclock(&attr, clock);
  pthread_cond_t c;
  CHECK(pthread_cond_init(&c, &attr) == 0);
  pthread_mutex_t m;
  pthread_mutex_init(&m, nullptr);

  struct timespec t0;
  clock_gettime(clock, &t0);
  struct timespec until = deadline(clock, 50);
  pthread_mutex_lock(&m);
  int r;
  do {  // un despertar espurio no cuenta: se espera hasta el timeout
    r = pthread_cond_timedwait(&c, &m, &until);
  } while (r == 0);
  pthread_mutex_unlock(&m);
  CHECK(r == ETIMEDOUT);
  CHECK(ns_since(clock, &t0) >= 50'000'000LL);
  return 0;
}

enum { ITEMS = 100'000 };

static struct {
  pthread_mutex_t m;
  pthread_cond_t not_empty, not_full;
  int slot, full;
  long long sum;
} q = {.not_empty = PTHREAD_COND_INITIALIZER, .not_full = PTHREAD_COND_INITIALIZER};

static void *producer(void *) {
  for (int i = 1; i <= ITEMS; i++) {
    pthread_mutex_lock(&q.m);
    while (q.full)
      pthread_cond_wait(&q.not_full, &q.m);
    q.slot = i;
    q.full = 1;
    pthread_cond_signal(&q.not_empty);
    pthread_mutex_unlock(&q.m);
  }
  return nullptr;
}

static void *consumer(void *) {
  for (int i = 1; i <= ITEMS; i++) {
    pthread_mutex_lock(&q.m);
    while (!q.full)
      pthread_cond_wait(&q.not_empty, &q.m);
    q.sum += q.slot;
    q.full = 0;
    pthread_cond_signal(&q.not_full);
    pthread_mutex_unlock(&q.m);
  }
  return nullptr;
}

enum { WAITERS = 8 };

static struct {
  pthread_mutex_t m;
  pthread_cond_t go;
  int open, woke;
} b = {.go = PTHREAD_COND_INITIALIZER};

static void *waiter(void *) {
  pthread_mutex_lock(&b.m);
  while (!b.open)
    pthread_cond_wait(&b.go, &b.m);
  b.woke++;
  pthread_mutex_unlock(&b.m);
  return nullptr;
}

int main(void) {
  CHECK(timeout_on(CLOCK_MONOTONIC) == 0);
  CHECK(timeout_on(CLOCK_REALTIME) == 0);

  pthread_mutex_init(&q.m, nullptr);
  pthread_t p, c;
  CHECK(pthread_create(&p, nullptr, producer, nullptr) == 0);
  CHECK(pthread_create(&c, nullptr, consumer, nullptr) == 0);
  pthread_join(p, nullptr);
  pthread_join(c, nullptr);
  CHECK(q.sum == (long long)ITEMS * (ITEMS + 1) / 2);

  pthread_mutex_init(&b.m, nullptr);
  pthread_t w[WAITERS];
  for (int i = 0; i < WAITERS; i++)
    CHECK(pthread_create(&w[i], nullptr, waiter, nullptr) == 0);
  pthread_mutex_lock(&b.m);
  b.open = 1;
  pthread_cond_broadcast(&b.go);
  pthread_mutex_unlock(&b.m);
  for (int i = 0; i < WAITERS; i++)
    pthread_join(w[i], nullptr);
  CHECK(b.woke == WAITERS);

  printf("pthread_cond: timeout (2 relojes), %d items productor/consumidor, broadcast a %d\n",
         ITEMS, WAITERS);
  return 0;
}
