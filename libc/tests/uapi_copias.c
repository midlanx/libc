// Las copias de la UAPI que la libc no puede evitar (headers del kernel que chocan con los de LLVM libc), contra
// el header del kernel: ver uapi_copias.h. Falla si algún valor difiere, o si las tablas no son del mismo largo.
#include <stdio.h>
#include <string.h>

#include <endian.h>

#include "uapi_copias.h"

int main(void) {
  int fallas = 0;
  if (libc_pares_n != kernel_pares_n) {
    printf("FALLA: las tablas no son del mismo largo (%u de la libc, %u del kernel)\n", libc_pares_n,
           kernel_pares_n);
    return 1;
  }
  for (unsigned i = 0; i < libc_pares_n; i++) {
    if (strcmp(libc_pares[i].nombre, kernel_pares[i].nombre) != 0 || libc_pares[i].valor != kernel_pares[i].valor) {
      printf("FALLA: %s: la libc dice %lld, el kernel %lld\n", libc_pares[i].nombre, libc_pares[i].valor,
             kernel_pares[i].valor);
      fallas++;
    }
  }
  if (kernel_big_pares_n != 1 || kernel_big_pares[0].valor != __BIG_ENDIAN) {
    printf("FALLA: __BIG_ENDIAN: la libc dice %lld, el kernel %lld\n", (long long)__BIG_ENDIAN,
           kernel_big_pares[0].valor);
    fallas++;
  }
  if (fallas != 0)
    return 1;
  printf("uapi_copias: %u copias de la libc iguales al header del kernel (+ __BIG_ENDIAN)\n", libc_pares_n);
  return 0;
}
