// malloc y compañía (libc/rt/src/memoria.rs) sobre el heap de midlanx-core: las reglas de C y POSIX que pone la libc.
// El malloc en sí (clases, hilos, rseq, fork) lo prueba midlanx-core.
#include <errno.h>
#include <malloc.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <signal.h>
#include <unistd.h>

#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                        \
    }                                                                  \
  } while (0)

// Por punteros volátiles: si no, clang borra los pares malloc/free y calcula él los errores.
static void *(*volatile m)(size_t) = malloc;
static void *(*volatile c)(size_t, size_t) = calloc;
static void *(*volatile r)(void *, size_t) = realloc;
static void *(*volatile al)(size_t, size_t) = aligned_alloc;
static void (*volatile f)(void *) = free;

static int es(const unsigned char *p, int v, size_t n) {
  for (size_t i = 0; i < n; i++)
    if (p[i] != v)
      return 0;
  return 1;
}

static void *pide(void *n) { return memset(m((size_t)n), 0x5a, (size_t)n); }
static void *suelto(void *cuenta) {
  f(m(100));
  __atomic_add_fetch((int *)cuenta, 1, __ATOMIC_RELEASE);
  return nullptr;
}

int main(void) {
  f(nullptr);
  CHECK(malloc_usable_size(nullptr) == 0);

  // Todos los tamaños de clase y varios grandes: alineado a 16, usable, y realloc conserva el contenido.
  for (size_t n = 0; n < (4u << 20); n = n < 64 ? n + 1 : n + n / 5) {
    unsigned char *p = m(n);
    CHECK(p && (uintptr_t)p % 16 == 0 && malloc_usable_size(p) >= n);
    memset(p, 0xa5, n);
    unsigned char *q = r(p, n * 2 + 1);
    CHECK(q && es(q, 0xa5, n));
    q = r(q, n / 2 + 1);
    CHECK(q && es(q, 0xa5, n / 2));
    f(q);
    p = c(1, n); // sobre memoria recién ensuciada
    CHECK(p && es(p, 0, n));
    f(p);
  }

  // Los errores.
  errno = 0;
  CHECK(!m(PTRDIFF_MAX) && errno == ENOMEM);
  errno = 0;
  CHECK(!m(SIZE_MAX) && errno == ENOMEM);
  errno = 0;
  CHECK(!c(SIZE_MAX / 2, 4) && errno == ENOMEM); // el producto da la vuelta
  char *k = m(10);
  strcpy(k, "sigue");
  errno = 0;
  CHECK(!r(k, SIZE_MAX - 100) && errno == ENOMEM && !strcmp(k, "sigue")); // el bloque viejo queda
  CHECK(!r(k, 0));
  CHECK((k = r(nullptr, 5)) != nullptr);
  f(k);

  // Las alineaciones, también las de más de un tramo (64 KiB).
  for (size_t a = 1; a <= (1u << 21); a *= 2)
    for (size_t n = 1; n < 300000; n = n * 7 + 1) {
      char *p = al(a, n);
      CHECK(p && (uintptr_t)p % a == 0 && (uintptr_t)p % 16 == 0 && malloc_usable_size(p) >= n);
      memset(p, 1, n);
      f(p);
    }
  errno = 0;
  CHECK(!al(24, 48) && errno == EINVAL);
  errno = 0;
  CHECK(!al(0, 48) && errno == EINVAL);
  void *p = (void *)7;
  errno = 0;
  CHECK(posix_memalign(&p, 4, 8) == EINVAL && posix_memalign(&p, 48, 8) == EINVAL && p == (void *)7);
  CHECK(posix_memalign(&p, 64, SIZE_MAX / 2) == ENOMEM && p == (void *)7 && errno == 0);
  CHECK(posix_memalign(&p, 4096, 10) == 0 && (uintptr_t)p % 4096 == 0);
  f(p);

  // Pedida en un hilo que ya terminó, liberada acá.
  for (int i = 0; i < 200; i++) {
    pthread_t t;
    CHECK(pthread_create(&t, nullptr, pide, (void *)(size_t)(i * 37 + 1)) == 0);
    CHECK(pthread_join(t, &p) == 0 && es(p, 0x5a, i * 37 + 1));
    f(p);
  }

  // Hilos soltados que usan malloc: desmapean su propia pila y su TLS, donde el malloc tenía su área de rseq.
  static int cuenta;
  pthread_attr_t a;
  pthread_attr_init(&a);
  pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
  for (int i = 0; i < 2000; i++) {
    pthread_t t;
    int e;
    while ((e = pthread_create(&t, &a, suelto, &cuenta)) == EAGAIN)
      usleep(100);
    CHECK(e == 0);
  }
  while (__atomic_load_n(&cuenta, __ATOMIC_ACQUIRE) < 2000)
    usleep(100);

  // Un free doble y uno de algo que no es del malloc no pasan en silencio: SIGABRT.
  for (int caso = 0; caso < 2; caso++) {
    pid_t h = fork();
    if (h == 0) {
      prctl(PR_SET_DUMPABLE, 0, 0, 0, 0);
      close(2);
      char *b = m(40000);
      if (caso == 0) {
        f(b);
        f(b);
      } else {
        f(&cuenta);
      }
      _exit(0);
    }
    int st;
    CHECK(waitpid(h, &st, 0) == h);
    printf("free %s: %s %d\n", caso ? "de una variable" : "doble", WIFSIGNALED(st) ? "señal" : "salió con",
           WIFSIGNALED(st) ? WTERMSIG(st) : WEXITSTATUS(st));
    CHECK(WIFSIGNALED(st) && WTERMSIG(st) == SIGABRT);
  }
  puts("memoria: OK");
  return 0;
}
