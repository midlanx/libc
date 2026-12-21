// Lo único de la estructura privada de LLVM libc 22.1.8 que lee la isla, contra su propio header
// (llvm-project/libc, fijado): si una versión nueva lo mueve, esto no compila y la suite falla.
//
// - libc/rt/src/sched.rs (LLVM_TID_OFFSET) y libmidland-c (pthread_kill, pthread_getcpuclockid):
//   el tid de OTRO hilo de LLVM está sólo en ThreadAttributes::tid (lo escribe el kernel con
//   CLONE_PARENT_SETTID, linux/thread.cpp:303); LLVM no lo expone por ninguna función pública.
// - libc/rt/src/hilos.rs: `self` es un Thread con un solo campo, el puntero attrib (se lee entero,
//   sólo para saber si es nulo), y thread_exit recibe un ThreadReturnValue de 8 bytes y un
//   ThreadStyle de 1 byte (POSIX = 1).
#include "src/__support/threads/thread.h"
#include <stddef.h>
#include <stdio.h>

namespace L = LIBC_NAMESPACE;
static_assert(offsetof(L::ThreadAttributes, tid) == 0x34, "ThreadAttributes::tid se movió: actualizar LLVM_TID_OFFSET");
static_assert(sizeof(L::Thread) == sizeof(void *) && offsetof(L::Thread, attrib) == 0, "Thread ya no es {attrib}");
static_assert(sizeof(L::ThreadReturnValue) == 8, "ThreadReturnValue cambió de tamaño");
static_assert(sizeof(L::ThreadStyle) == 1 && (unsigned)L::ThreadStyle::POSIX == 1, "ThreadStyle cambió");

int main() {
  printf("llvm_layout: OK (ThreadAttributes::tid en 0x%zx, Thread = {attrib}, ThreadReturnValue 8 B, ThreadStyle::POSIX = 1)\n",
         offsetof(L::ThreadAttributes, tid));
  return 0;
}
