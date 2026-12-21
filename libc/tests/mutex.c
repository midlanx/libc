// Mutex sobre futex: contención, recursivo, errorcheck, trylock, timedlock y la cara C11.

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <threads.h>
#include <time.h>

#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                        \
    }                                                                  \
  } while (0)

enum { THREADS = 8, INCREMENTS = 200'000 };

static pthread_mutex_t counter_lock = PTHREAD_MUTEX_INITIALIZER;
static long counter;

static void *increment(void *) {
  for (int i = 0; i < INCREMENTS; i++) {
    pthread_mutex_lock(&counter_lock);
    counter++;
    pthread_mutex_unlock(&counter_lock);
  }
  return nullptr;
}

static pthread_mutex_t *shared;
static int other_result;

static void *try_from_other(void *) {
  other_result = pthread_mutex_trylock(shared);
  if (other_result == 0)
    pthread_mutex_unlock(shared);
  return nullptr;
}

static int try_from_other_thread(pthread_mutex_t *m) {
  shared = m;
  pthread_t t;
  pthread_create(&t, nullptr, try_from_other, nullptr);
  pthread_join(t, nullptr);
  return other_result;
}

static pthread_mutex_t make(int type) {
  pthread_mutexattr_t attr;
  pthread_mutexattr_init(&attr);
  pthread_mutexattr_settype(&attr, type);
  pthread_mutex_t m;
  pthread_mutex_init(&m, &attr);
  return m;
}

static int c11_worker_done;
static mtx_t c11_m;
static cnd_t c11_c;

static int c11_worker(void *) {
  mtx_lock(&c11_m);
  c11_worker_done = 1;
  cnd_signal(&c11_c);
  mtx_unlock(&c11_m);
  return 0;
}

int main(void) {
  // Contención: 8 threads, 1.600.000 secciones críticas, ninguna se pierde.
  pthread_t t[THREADS];
  for (int i = 0; i < THREADS; i++)
    CHECK(pthread_create(&t[i], nullptr, increment, nullptr) == 0);
  for (int i = 0; i < THREADS; i++)
    pthread_join(t[i], nullptr);
  CHECK(counter == (long)THREADS * INCREMENTS);

  // Normal: trylock sobre un mutex tomado da EBUSY.
  pthread_mutex_t normal = make(PTHREAD_MUTEX_NORMAL);
  CHECK(pthread_mutex_lock(&normal) == 0);
  CHECK(pthread_mutex_trylock(&normal) == EBUSY);
  CHECK(pthread_mutex_unlock(&normal) == 0);
  CHECK(pthread_mutex_destroy(&normal) == 0);

  // Recursivo: el dueño entra 3 veces; otro thread no puede hasta que salga 3 veces.
  pthread_mutex_t rec = make(PTHREAD_MUTEX_RECURSIVE);
  CHECK(pthread_mutex_lock(&rec) == 0);
  CHECK(pthread_mutex_lock(&rec) == 0);
  CHECK(pthread_mutex_trylock(&rec) == 0);
  CHECK(try_from_other_thread(&rec) == EBUSY);
  CHECK(pthread_mutex_unlock(&rec) == 0);
  CHECK(pthread_mutex_unlock(&rec) == 0);
  CHECK(try_from_other_thread(&rec) == EBUSY);
  CHECK(pthread_mutex_unlock(&rec) == 0);
  CHECK(try_from_other_thread(&rec) == 0);

  // Errorcheck: relock del dueño es EDEADLK; soltar sin ser dueño es EPERM.
  pthread_mutex_t ec = make(PTHREAD_MUTEX_ERRORCHECK);
  CHECK(pthread_mutex_unlock(&ec) == EPERM);
  CHECK(pthread_mutex_lock(&ec) == 0);
  CHECK(pthread_mutex_lock(&ec) == EDEADLK);
  CHECK(pthread_mutex_unlock(&ec) == 0);

  // Timedlock: tomado por este thread, con deadline de 30 ms vence (es un mutex normal).
  pthread_mutex_t timed = make(PTHREAD_MUTEX_NORMAL);
  pthread_mutex_lock(&timed);
  struct timespec until;
  clock_gettime(CLOCK_REALTIME, &until);
  until.tv_nsec += 30'000'000;
  until.tv_sec += until.tv_nsec / 1'000'000'000;
  until.tv_nsec %= 1'000'000'000;
  CHECK(pthread_mutex_timedlock(&timed, &until) == ETIMEDOUT);
  pthread_mutex_unlock(&timed);

  // C11 sobre lo mismo: mtx_trylock, recursivo y cnd con otro thread.
  mtx_t m11;
  CHECK(mtx_init(&m11, mtx_plain | mtx_recursive) == thrd_success);
  CHECK(mtx_lock(&m11) == thrd_success);
  CHECK(mtx_trylock(&m11) == thrd_success);
  CHECK(mtx_unlock(&m11) == thrd_success);
  CHECK(mtx_unlock(&m11) == thrd_success);
  mtx_destroy(&m11);

  CHECK(mtx_init(&c11_m, mtx_plain) == thrd_success);
  CHECK(cnd_init(&c11_c) == thrd_success);
  thrd_t w;
  CHECK(thrd_create(&w, c11_worker, nullptr) == thrd_success);
  mtx_lock(&c11_m);
  while (!c11_worker_done)
    CHECK(cnd_wait(&c11_c, &c11_m) == thrd_success);
  mtx_unlock(&c11_m);
  thrd_join(w, nullptr);

  // thrd_sleep duerme al menos lo pedido; thrd_yield no falla.
  struct timespec t0, t1;
  clock_gettime(CLOCK_MONOTONIC, &t0);
  CHECK(thrd_sleep(&(struct timespec){.tv_nsec = 20'000'000}, nullptr) == 0);
  clock_gettime(CLOCK_MONOTONIC, &t1);
  CHECK((t1.tv_sec - t0.tv_sec) * 1'000'000'000LL + (t1.tv_nsec - t0.tv_nsec) >= 20'000'000LL);
  thrd_yield();

  printf("mutex: %d threads x %d sin perder ninguno; recursivo, errorcheck, trylock, timedlock, "
         "C11, thrd_sleep\n",
         THREADS, INCREMENTS);
  return 0;
}
