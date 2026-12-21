// pthread_getattr_np: el stack del thread principal, de un thread creado con un tamaño pedido
// (desde adentro y desde afuera, por los offsets de ThreadAttributes: tienen que coincidir), y
// HUGE_VALL del overlay de <math.h>.
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define CHECK(c)                                                                                   \
  do {                                                                                             \
    if (!(c)) {                                                                                    \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #c);                                         \
      return 1;                                                                                    \
    }                                                                                              \
  } while (0)

static int bounds(pthread_t t, uintptr_t *lo, uintptr_t *hi) {
  pthread_attr_t a;
  int rc = pthread_getattr_np(t, &a);
  if (rc != 0)
    return rc;
  void *s;
  size_t n;
  rc = pthread_attr_getstack(&a, &s, &n);
  pthread_attr_destroy(&a);
  *lo = (uintptr_t)s;
  *hi = (uintptr_t)s + n;
  return rc;
}

enum { REQ = 512 * 1024 };
static _Atomic uintptr_t th_local, th_lo, th_hi;
static atomic_int th_rc = -1, release_th;

static void *worker(void *) {
  volatile char here = 0;
  uintptr_t lo, hi;
  int rc = bounds(pthread_self(), &lo, &hi);
  th_local = (uintptr_t)&here;
  th_lo = lo;
  th_hi = hi;
  th_rc = rc;
  while (!release_th) {
  }
  return nullptr;
}

int main(void) {
  volatile char here = 0;
  uintptr_t lo, hi;
  CHECK(bounds(pthread_self(), &lo, &hi) == 0);
  CHECK(lo < (uintptr_t)&here && (uintptr_t)&here < hi);
  CHECK(hi - lo >= 128 * 1024); // el principal: hasta RLIMIT_STACK
  printf("principal: [%#lx, %#lx) %lu KiB, la variable local adentro\n", (unsigned long)lo,
         (unsigned long)hi, (unsigned long)((hi - lo) / 1024));

  pthread_attr_t a;
  CHECK(pthread_attr_init(&a) == 0);
  CHECK(pthread_attr_setstacksize(&a, REQ) == 0);
  pthread_t t;
  CHECK(pthread_create(&t, &a, worker, nullptr) == 0);
  pthread_attr_destroy(&a);
  while (th_rc == -1) {
  }
  CHECK(th_rc == 0);
  CHECK(th_lo < th_local && th_local < th_hi);
  CHECK(th_hi - th_lo == REQ); // exacto: no el mapeo, que incluye el TLS
  uintptr_t olo, ohi;
  CHECK(bounds(t, &olo, &ohi) == 0); // desde afuera: offsets de ThreadAttributes
  CHECK(olo <= th_local && th_local < ohi);
  CHECK(olo == th_lo && ohi == th_hi); // desde adentro y desde afuera, lo mismo
  release_th = 1;
  CHECK(pthread_join(t, nullptr) == 0);
  printf("thread de %d KiB: desde adentro [%#lx, %#lx) %lu KiB; desde afuera [%#lx, %#lx) %lu "
         "KiB; la variable local adentro en los dos\n",
         REQ / 1024, (unsigned long)th_lo, (unsigned long)th_hi,
         (unsigned long)((th_hi - th_lo) / 1024), (unsigned long)olo, (unsigned long)ohi,
         (unsigned long)((ohi - olo) / 1024));
  CHECK(isinf(HUGE_VALL) && HUGE_VALL > 0);
  printf("HUGE_VALL: +inf\n");
  return 0;
}
