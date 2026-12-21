// La tabla de la libc de uapi_copias.def: con los headers de la libc (los overlays de libc/include y los de LLVM).
#include <elf.h>
#include <endian.h>
#include <stddef.h>
#include <sys/resource.h>
#include <time.h>

#include "internal/kernel_abi.h"
#include "uapi_copias.h"

#define PAR(n, l, k) {#n, (long long)(l)},
const struct par libc_pares[] = {
#include "uapi_copias.def"
};
#undef PAR
const unsigned libc_pares_n = sizeof libc_pares / sizeof libc_pares[0];
