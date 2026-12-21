// Mutex POSIX y C11 sobre futex: normal, recursivo y con chequeo de errores, más trylock y lock
// con timeout.
//
// Reemplaza a los de LLVM libc 22.1.8, que no tienen trylock, ni timedlock, ni mutex recursivos
// ("TODO: support shared/recursive/robust mutexes", libc/src/__support/threads/unix_mutex.h).
// libc++ (std::recursive_mutex, try_lock) y Mesa los necesitan.
//
// Se usa el almacenamiento de pthread_mutex_t de LLVM libc tal cual (32 bytes), con este
// significado propio para sus campos:
//   __ftxw.__word  palabra del futex: 0 libre, 1 tomado, 2 tomado y con alguien esperando
//   __recursive    tipo: PTHREAD_MUTEX_NORMAL, _ERRORCHECK o _RECURSIVE
//   __timed        distinto de 0: compartido entre procesos (futex no privado)
//   __owner        thread dueño (ver self()), sólo para recursivo y errorcheck
//   __lock_count   profundidad de recursión
// PTHREAD_MUTEX_INITIALIZER es todo cero: un mutex normal, privado y libre.
//
// El protocolo del futex es el de "Futexes Are Tricky" (Drepper), mutex 2: tomar sin syscall si
// está libre; si no, marcar 2 y dormir; al soltar, despertar sólo si alguien marcó 2.

#include <errno.h>
#include <linux/futex.h>
#include <pthread.h>
#include <sys/syscall.h>
#include <threads.h>
#include <time.h>

#include "arch/x86_64/syscall.h"

enum : unsigned int { FREE = 0, TAKEN = 1, CONTENDED = 2 };

// Identidad del thread sin syscall: la dirección de una variable thread_local es única por thread
// mientras el thread vive, que es todo lo que un dueño de mutex necesita.
static thread_local char self_marker;
static void *self(void) { return &self_marker; }

static unsigned int *word(pthread_mutex_t *m) { return &m->__ftxw.__word; }
static int private_flag(const pthread_mutex_t *m) { return m->__timed ? 0 : FUTEX_PRIVATE_FLAG; }

int pthread_mutex_init(pthread_mutex_t *restrict m, const pthread_mutexattr_t *restrict attr) {
  *m = (pthread_mutex_t)PTHREAD_MUTEX_INITIALIZER;
  if (attr == nullptr)
    return 0;
  int type, pshared;
  if (pthread_mutexattr_gettype(attr, &type) != 0 ||
      pthread_mutexattr_getpshared(attr, &pshared) != 0)
    return EINVAL;
  m->__recursive = (unsigned char)type;
  m->__timed = pshared == PTHREAD_PROCESS_SHARED;
  return 0;
}

int pthread_mutex_destroy(pthread_mutex_t *m) {
  return __atomic_load_n(word(m), __ATOMIC_RELAXED) == FREE ? 0 : EBUSY;
}

static bool try_take(pthread_mutex_t *m) {
  unsigned int expected = FREE;
  return __atomic_compare_exchange_n(word(m), &expected, TAKEN, false, __ATOMIC_ACQUIRE,
                                     __ATOMIC_RELAXED);
}

// Toma el futex; con abstime (CLOCK_REALTIME, como pide POSIX) puede volver ETIMEDOUT.
static int take(pthread_mutex_t *m, const struct timespec *abstime) {
  if (try_take(m))
    return 0;
  int op = FUTEX_WAIT_BITSET | FUTEX_CLOCK_REALTIME | private_flag(m);
  while (__atomic_exchange_n(word(m), CONTENDED, __ATOMIC_ACQUIRE) != FREE) {
    long r = midland_syscall6(SYS_futex, (long)word(m), op, CONTENDED, (long)abstime, 0,
                              FUTEX_BITSET_MATCH_ANY);
    if (r == -ETIMEDOUT)
      return ETIMEDOUT;
  }
  return 0;
}

// Lo común a lock, trylock y timedlock: recursión y chequeo de dueño antes de tocar el futex.
static int acquire(pthread_mutex_t *m, bool blocking, const struct timespec *abstime) {
  int type = m->__recursive;
  if (type != PTHREAD_MUTEX_NORMAL && m->__owner == self()) {
    if (type == PTHREAD_MUTEX_ERRORCHECK)
      return EDEADLK;
    if (m->__lock_count == ~0ULL)
      return EAGAIN;
    m->__lock_count++;
    return 0;
  }
  if (abstime != nullptr && (abstime->tv_nsec < 0 || abstime->tv_nsec >= 1'000'000'000))
    return EINVAL;
  int err = blocking ? take(m, abstime) : (try_take(m) ? 0 : EBUSY);
  if (err != 0)
    return err;
  if (type != PTHREAD_MUTEX_NORMAL) {
    m->__owner = self();
    m->__lock_count = 1;
  }
  return 0;
}

int pthread_mutex_lock(pthread_mutex_t *m) { return acquire(m, true, nullptr); }
int pthread_mutex_trylock(pthread_mutex_t *m) { return acquire(m, false, nullptr); }
int pthread_mutex_timedlock(pthread_mutex_t *restrict m, const struct timespec *restrict abstime) {
  return acquire(m, true, abstime);
}

int pthread_mutex_unlock(pthread_mutex_t *m) {
  if (m->__recursive != PTHREAD_MUTEX_NORMAL) {
    if (m->__owner != self())
      return EPERM;
    if (--m->__lock_count > 0)
      return 0;
    m->__owner = nullptr;
  }
  if (__atomic_exchange_n(word(m), FREE, __ATOMIC_RELEASE) == CONTENDED)
    midland_syscall6(SYS_futex, (long)word(m), FUTEX_WAKE | private_flag(m), 1, 0, 0, 0);
  return 0;
}

// C11: mtx_t es el mismo tipo que pthread_mutex_t en LLVM libc.

static int c11_result(int err) {
  switch (err) {
  case 0: return thrd_success;
  case EBUSY: return thrd_busy;
  case ETIMEDOUT: return thrd_timedout;
  default: return thrd_error;
  }
}

int mtx_init(mtx_t *m, int type) {
  *m = (mtx_t)PTHREAD_MUTEX_INITIALIZER;
  if (type & mtx_recursive)
    m->__recursive = PTHREAD_MUTEX_RECURSIVE;
  return thrd_success;
}

void mtx_destroy([[maybe_unused]] mtx_t *m) {}
int mtx_lock(mtx_t *m) { return c11_result(pthread_mutex_lock(m)); }
int mtx_trylock(mtx_t *m) { return c11_result(pthread_mutex_trylock(m)); }
int mtx_timedlock(mtx_t *restrict m, const struct timespec *restrict abstime) {
  return c11_result(pthread_mutex_timedlock(m, abstime));
}
int mtx_unlock(mtx_t *m) { return c11_result(pthread_mutex_unlock(m)); }

// thrd_sleep y thrd_yield: LLVM libc no los trae. thrd_sleep devuelve 0, -1 si una señal lo
// interrumpió (con lo que faltaba en `remaining`), u otro negativo ante un error.
int thrd_sleep(const struct timespec *duration, struct timespec *remaining) {
  long r = midland_syscall6(SYS_nanosleep, (long)duration, (long)remaining, 0, 0, 0, 0);
  return r == 0 ? 0 : r == -EINTR ? -1 : -2;
}

void thrd_yield(void) { midland_syscall6(SYS_sched_yield, 0, 0, 0, 0, 0, 0); }
