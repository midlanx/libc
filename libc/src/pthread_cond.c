// Variables de condición POSIX sobre futex.
//
// Diseño: un contador de secuencia. Esperar es leer la secuencia, soltar el mutex y dormir en el
// futex mientras la secuencia no cambie; signal y broadcast la incrementan y despiertan a 1 o a
// todos. El kernel hace la parte difícil: si la secuencia cambió entre la lectura y el
// FUTEX_WAIT, el wait vuelve en el acto con EAGAIN y no se pierde ningún aviso.
//
// Límite conocido: si entre la lectura y el FUTEX_WAIT ocurren exactamente 2^32 signals, el
// waiter duerme hasta el próximo. POSIX permite despertares espurios, no avisos perdidos; este
// caso exige 4.294.967.296 signals en esa ventana de instrucciones.

#include <errno.h>
#include <limits.h>
#include <linux/futex.h>
#include <pthread.h>
#include <sys/syscall.h>
#include <threads.h>

#include "arch/x86_64/syscall.h"

static long futex(unsigned int *word, int op, unsigned int val, const struct timespec *ts,
                  unsigned int val3) {
  return midland_syscall6(SYS_futex, (long)word, op, val, (long)ts, 0, val3);
}

static int private_flag(const pthread_cond_t *c) { return c->__pshared ? 0 : FUTEX_PRIVATE_FLAG; }

int pthread_cond_init(pthread_cond_t *restrict c, const pthread_condattr_t *restrict attr) {
  c->__seq = 0;
  c->__clock = CLOCK_REALTIME;
  c->__pshared = 0;
  if (attr != nullptr) {
    int pshared = PTHREAD_PROCESS_PRIVATE;
    clockid_t clock = CLOCK_REALTIME;
    if (pthread_condattr_getclock(attr, &clock) != 0 ||
        pthread_condattr_getpshared(attr, &pshared) != 0)
      return EINVAL;
    c->__clock = clock;
    c->__pshared = pshared == PTHREAD_PROCESS_SHARED;
  }
  return 0;
}

int pthread_cond_destroy([[maybe_unused]] pthread_cond_t *c) { return 0; }

static int wake(pthread_cond_t *c, int count) {
  __atomic_fetch_add(&c->__seq, 1, __ATOMIC_SEQ_CST);
  futex(&c->__seq, FUTEX_WAKE | private_flag(c), (unsigned int)count, nullptr, 0);
  return 0;
}

int pthread_cond_signal(pthread_cond_t *c) { return wake(c, 1); }
int pthread_cond_broadcast(pthread_cond_t *c) { return wake(c, INT_MAX); }

int pthread_cond_timedwait(pthread_cond_t *restrict c, pthread_mutex_t *restrict m,
                           const struct timespec *restrict abstime) {
  if (abstime != nullptr && (abstime->tv_nsec < 0 || abstime->tv_nsec >= 1'000'000'000))
    return EINVAL;

  unsigned int seq = __atomic_load_n(&c->__seq, __ATOMIC_SEQ_CST);
  int err = pthread_mutex_unlock(m);
  if (err != 0)
    return err;

  // FUTEX_WAIT_BITSET toma el timeout como tiempo ABSOLUTO, en CLOCK_MONOTONIC salvo que se pida
  // FUTEX_CLOCK_REALTIME: es exactamente la semántica de pthread_cond_timedwait.
  int op = FUTEX_WAIT_BITSET | private_flag(c);
  if (c->__clock == CLOCK_REALTIME)
    op |= FUTEX_CLOCK_REALTIME;
  long r = futex(&c->__seq, op, seq, abstime, FUTEX_BITSET_MATCH_ANY);

  // EAGAIN (la secuencia ya cambió) y EINTR son despertares válidos: el que llama re-chequea.
  int result = r == -ETIMEDOUT ? ETIMEDOUT : 0;
  err = pthread_mutex_lock(m);
  return err != 0 ? err : result;
}

int pthread_cond_wait(pthread_cond_t *restrict c, pthread_mutex_t *restrict m) {
  return pthread_cond_timedwait(c, m, nullptr);
}

// C11: cnd_t de LLVM libc se usa como almacenamiento de un pthread_cond_t. Los cnd_* de LLVM no
// sirven acá: operan sobre su propio mutex, y los mtx_* de MidlandUI son los de pthread_mutex.c.
static_assert(sizeof(cnd_t) >= sizeof(pthread_cond_t));
static_assert(alignof(cnd_t) >= alignof(pthread_cond_t));

static pthread_cond_t *as_cond(cnd_t *c) { return (pthread_cond_t *)c; }

int cnd_init(cnd_t *c) { return pthread_cond_init(as_cond(c), nullptr) == 0 ? thrd_success : thrd_error; }
void cnd_destroy(cnd_t *c) { pthread_cond_destroy(as_cond(c)); }
int cnd_signal(cnd_t *c) { return pthread_cond_signal(as_cond(c)) == 0 ? thrd_success : thrd_error; }
int cnd_broadcast(cnd_t *c) {
  return pthread_cond_broadcast(as_cond(c)) == 0 ? thrd_success : thrd_error;
}
int cnd_wait(cnd_t *c, mtx_t *m) {
  return pthread_cond_wait(as_cond(c), m) == 0 ? thrd_success : thrd_error;
}
int cnd_timedwait(cnd_t *restrict c, mtx_t *restrict m, const struct timespec *restrict abstime) {
  int r = pthread_cond_timedwait(as_cond(c), m, abstime);  // TIME_UTC es CLOCK_REALTIME
  return r == 0 ? thrd_success : r == ETIMEDOUT ? thrd_timedout : thrd_error;
}
