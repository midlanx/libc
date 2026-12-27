// <execinfo.h>: la pila de llamadas. LLVM libc 22.1.8 no lo trae. Ver src/backtrace.c: pide libunwind, que en un
// programa de C++ o Swift ya está y en uno de C hay que enlazar.
#pragma once

#include <__llvm-libc-common.h>

__BEGIN_C_DECLS

// Las direcciones de retorno, desde quien llama hacia afuera. Devuelve cuántas.
int backtrace(void **, int);

// Un texto por dirección, en un solo bloque: se libera con un free.
char **backtrace_symbols(void *const *, int);

__END_C_DECLS
