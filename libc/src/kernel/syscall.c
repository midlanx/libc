// syscall(2): la puerta genérica a cualquier syscall del kernel. LLVM libc 22.1.8 no la tiene;
// libdispatch la usa para gettid, futex y otras que no tienen wrapper.
//
// Hasta 6 argumentos, todos de 64 bits. Lee siempre los 6 con va_arg: si el que llama pasó menos,
// los demás son basura que el kernel ignora porque esa syscall no los mira.
#include <stdarg.h>
#include <unistd.h>

#include "internal/syscall_ret.h"

long syscall(long number, ...) {
  va_list ap;
  va_start(ap, number);
  long a1 = va_arg(ap, long);
  long a2 = va_arg(ap, long);
  long a3 = va_arg(ap, long);
  long a4 = va_arg(ap, long);
  long a5 = va_arg(ap, long);
  long a6 = va_arg(ap, long);
  va_end(ap);
  return midland_syscall(number, a1, a2, a3, a4, a5, a6);
}
