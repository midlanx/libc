// Las copias de la UAPI que la libc no puede evitar, contra el header del kernel (L2): cada uno de los dos TU
// (uapi_copias_libc.c con los headers de la libc, uapi_copias_kernel*.c sólo con los del kernel) arma su tabla de
// pares con uapi_copias.def, y uapi_copias.c las compara. Van en TU aparte porque esos headers del kernel no se
// pueden incluir junto a los de LLVM libc (ése es el porqué de cada copia). Si un nombre no está en el header del
// kernel, el TU del kernel no compila: falla ruidoso, no en silencio.
#pragma once

struct par {
  const char *nombre;
  long long valor;
};

extern const struct par libc_pares[];
extern const unsigned libc_pares_n;
extern const struct par kernel_pares[];
extern const unsigned kernel_pares_n;
extern const struct par kernel_big_pares[];
extern const unsigned kernel_big_pares_n;
