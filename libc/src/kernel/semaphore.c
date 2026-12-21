// Semáforos POSIX sin nombre sobre futex. LLVM libc 22.1.8 no trae <semaphore.h>.
//
// Diseño: __value es el contador y la palabra del futex. sem_wait baja el contador con un CAS si
// es > 0; si es 0 se anota en __nwaiters y duerme con FUTEX_WAIT mientras el valor siga en 0 (si
// un post lo cambió justo antes, el kernel devuelve EAGAIN y se reintenta: no se pierde ningún
// aviso). sem_post sube el contador y, sólo si hay alguien anotado, despierta a uno. La
// anotación se hace antes de dormir y el post lee __nwaiters después de subir el valor, ambos
// con seq_cst: o el post ve al waiter, o el waiter ve el valor nuevo.
//
// pshared: 0 usa futex privado (más barato); distinto de 0, futex no privado, que funciona entre
// procesos si el sem_t está en memoria compartida.
#include <errno.h>
#include <limits.h>
#include <linux/futex.h>
#include <semaphore.h>
#include <sys/syscall.h>
#include <time.h>

#include "arch/x86_64/syscall.h"
#include "internal/syscall_ret.h"

static_assert(sizeof(sem_t) == 32, "sem_t tiene que medir 32 bytes");

static long futex(unsigned int *word, int op, unsigned int val, const struct timespec *ts,
                  unsigned int val3) {
  return midland_syscall6(SYS_futex, (long)word, op, val, (long)ts, 0, val3);
}

static int priv(const sem_t *s) { return s->__pshared ? 0 : FUTEX_PRIVATE_FLAG; }

int sem_init(sem_t *s, int pshared, unsigned int value) {
  if (value > (unsigned int)SEM_VALUE_MAX) {
    errno = EINVAL;
    return -1;
  }
  s->__value = value;
  s->__nwaiters = 0;
  s->__pshared = pshared != 0;
  return 0;
}

int sem_destroy([[maybe_unused]] sem_t *s) { return 0; }

// Baja el contador si es > 0. 1 si lo bajó, 0 si estaba en 0.
static int try_down(sem_t *s) {
  unsigned int v = __atomic_load_n(&s->__value, __ATOMIC_SEQ_CST);
  while (v > 0) {
    if (__atomic_compare_exchange_n(&s->__value, &v, v - 1, false, __ATOMIC_SEQ_CST,
                                    __ATOMIC_SEQ_CST))
      return 1;
  }
  return 0;
}

int sem_trywait(sem_t *s) {
  if (try_down(s))
    return 0;
  errno = EAGAIN;
  return -1;
}

// abstime == nullptr espera sin límite.
static int wait_common(sem_t *s, const struct timespec *abstime) {
  for (;;) {
    if (try_down(s))
      return 0;
    if (abstime != nullptr && (abstime->tv_nsec < 0 || abstime->tv_nsec >= 1'000'000'000)) {
      errno = EINVAL;  // POSIX: sólo hace falta validar si de verdad hay que esperar
      return -1;
    }
    __atomic_fetch_add(&s->__nwaiters, 1, __ATOMIC_SEQ_CST);
    long r;
    if (abstime == nullptr)
      r = futex(&s->__value, FUTEX_WAIT | priv(s), 0, nullptr, 0);
    else
      r = futex(&s->__value, FUTEX_WAIT_BITSET | FUTEX_CLOCK_REALTIME | priv(s), 0, abstime,
                FUTEX_BITSET_MATCH_ANY);
    __atomic_fetch_sub(&s->__nwaiters, 1, __ATOMIC_SEQ_CST);
    if (r == -ETIMEDOUT) {
      // Un post pudo llegar justo con el vencimiento: se le da la última chance.
      if (try_down(s))
        return 0;
      errno = ETIMEDOUT;
      return -1;
    }
    if (r == -EINTR) {
      errno = EINTR;
      return -1;
    }
    // 0 (despertado) o -EAGAIN (el valor ya cambió): a reintentar el CAS.
  }
}

int sem_wait(sem_t *s) { return wait_common(s, nullptr); }

int sem_timedwait(sem_t *restrict s, const struct timespec *restrict abstime) {
  return wait_common(s, abstime);
}

int sem_post(sem_t *s) {
  unsigned int v = __atomic_load_n(&s->__value, __ATOMIC_SEQ_CST);
  do {
    if (v == (unsigned int)SEM_VALUE_MAX) {
      errno = EOVERFLOW;
      return -1;
    }
  } while (!__atomic_compare_exchange_n(&s->__value, &v, v + 1, false, __ATOMIC_SEQ_CST,
                                        __ATOMIC_SEQ_CST));
  if (__atomic_load_n(&s->__nwaiters, __ATOMIC_SEQ_CST) > 0)
    futex(&s->__value, FUTEX_WAKE | priv(s), 1, nullptr, 0);
  return 0;
}

int sem_getvalue(sem_t *restrict s, int *restrict out) {
  *out = (int)__atomic_load_n(&s->__value, __ATOMIC_SEQ_CST);
  return 0;
}
