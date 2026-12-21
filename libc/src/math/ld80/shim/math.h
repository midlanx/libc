// Shim para compilar msun de FreeBSD sobre LLVM libc: el <math.h> de LLVM libc más los dos tipos
// internos que msun espera (FreeBSD los define en su math.h). No se instala: sólo lo ve ld80/.
#pragma once
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <math.h>
#pragma clang diagnostic pop
typedef double_t __double_t;
typedef float_t __float_t;
