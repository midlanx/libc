// Un programa con Rust de Midland y C, con una sola midlanx-core (la que trae el Rust, libc/core con la feature
// `prueba`): lo que pide un lado lo libera el otro, y un hilo de Rust usa las piezas de C.
#include <errno.h>
#include <malloc.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                        \
    }                                                                  \
  } while (0)

// libc/core/src/prueba.rs
extern uint8_t *prueba_pide(size_t n);              // Vec<u8> de n bytes en 0x5a, sin dueño
extern int prueba_libera(uint8_t *p, size_t n);     // lo toma como Vec<u8> de n bytes en 0xa5 y lo suelta
extern void *prueba_hilo(void *(*f)(void *), void *); // f en un hilo de Rust, con su join

static pthread_key_t clave;
static int destruido;
static void destruye(void *p) {
  destruido = *(int *)p;
  free(p);
}
static pthread_t de_rust;
static void *en_hilo_de_rust(void *a) {
  int *v = malloc(sizeof *v);
  *v = 41;
  pthread_setspecific(clave, v);
  de_rust = pthread_self();
  if (pthread_join(de_rust, nullptr) != EINVAL || pthread_kill(de_rust, 0) != 0)
    return nullptr;
  clockid_t reloj;
  pthread_attr_t at;
  void *pila;
  size_t n;
  if (pthread_getcpuclockid(de_rust, &reloj) || pthread_getattr_np(de_rust, &at) ||
      pthread_attr_getstack(&at, &pila, &n) || (char *)&n < (char *)pila || (char *)&n >= (char *)pila + n)
    return nullptr;
  return strcpy(malloc(32), a);
}

int main(void) {
  for (size_t n = 1; n < (2u << 20); n = n * 3 + 1) {
    uint8_t *p = prueba_pide(n);
    CHECK(p && p[0] == 0x5a && p[n - 1] == 0x5a && malloc_usable_size(p) >= n);
    p = realloc(p, n + 100); // C agranda y libera lo de Rust
    CHECK(p && p[n - 1] == 0x5a);
    free(p);
    p = memset(malloc(n), 0xa5, n);
    CHECK(prueba_libera(p, n)); // Rust libera lo de C
  }
  CHECK(pthread_key_create(&clave, destruye) == 0);
  char *s = prueba_hilo(en_hilo_de_rust, "desde un hilo de Rust");
  CHECK(s && !strcmp(s, "desde un hilo de Rust"));
  free(s);
  CHECK(destruido == 41); // el fin del hilo de Rust corrió el destructor de C
  puts("rust_c: OK");
  return 0;
}
