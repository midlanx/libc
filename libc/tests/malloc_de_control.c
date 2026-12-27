// Un malloc mínimo para los controles que se enlazan con LLVM libc sola (sin la isla ni midlanx-core): pide todo de
// una región y no devuelve nada. No está en ninguna biblioteca.
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

static alignas(16) char region[32 << 20];
static _Atomic size_t usado;

void *aligned_alloc(size_t al, size_t n) {
  // El tamaño va 16 bytes antes del bloque, para realloc.
  size_t total = n + al + 32;
  size_t i = __c11_atomic_fetch_add(&usado, (total + 15) & ~(size_t)15, __ATOMIC_RELAXED);
  if (n > sizeof region || i + total > sizeof region)
    return nullptr;
  size_t p = ((size_t)region + i + 16 + al - 1) & ~(al - 1);
  *(size_t *)(p - 16) = n;
  return (void *)p;
}
void *malloc(size_t n) { return aligned_alloc(16, n); }
void free(void *p) { (void)p; }
void *calloc(size_t n, size_t m) { return m && n > sizeof region / m ? nullptr : malloc(n * m); } // la región está en cero
void *realloc(void *p, size_t n) {
  void *q = malloc(n);
  if (p && q)
    memcpy(q, p, n < ((size_t *)p)[-2] ? n : ((size_t *)p)[-2]);
  return q;
}
