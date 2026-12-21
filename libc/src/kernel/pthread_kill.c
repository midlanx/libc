// pthread_kill: mandarle una señal a un thread concreto del proceso. LLVM libc 22.1.8 no la
// tiene (libdispatch la usa para despertar a sus workers).
//
// Hace falta el tid del thread destino. Igual que pthread_getcpuclockid (src/kernel/
// pthread_clock.c, ahí está el porqué completo), se lee ThreadAttributes::tid de LLVM libc por su
// offset (52, x86_64, LLVM libc 22.1.8), con las mismas defensas: tid <= 0 es ESRCH, y para el
// thread que llama se usa gettid sin leer nada. La señal va por tgkill(getpid, tid, sig), que el
// kernel valida: un tid que no es de nuestro proceso da ESRCH. Límite conocido, el mismo de
// POSIX: un pthread_t de un thread ya joineado es comportamiento indefinido (acá leería memoria
// liberada); la señal 0 sólo chequea que el thread exista.
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <sys/syscall.h>

#include "arch/x86_64/syscall.h"

#ifndef __x86_64__
#error "pthread_kill: el offset de ThreadAttributes::tid sólo está medido en x86_64"
#endif

enum { TID_OFFSET_IN_THREAD_ATTRIBUTES = 52 };

// La pública está en libc/rt (Rust, src/otros.rs): con un handle de un hilo de Midland actúa sobre
// la isla, y llama a esta sólo con handles de LLVM (contrato del gancho v2.1 §4).
int __midland_llvm_pthread_kill(pthread_t thread, int sig);
int __midland_llvm_pthread_kill(pthread_t thread, int sig) {
  if (sig < 0 || sig > NSIG)
    return EINVAL;
  if (thread.__attrib == nullptr)
    return ESRCH;
  long tid;
  if (pthread_equal(thread, pthread_self())) {
    tid = midland_syscall6(SYS_gettid, 0, 0, 0, 0, 0, 0);
  } else {
    tid = *(const volatile int *)((const char *)thread.__attrib + TID_OFFSET_IN_THREAD_ATTRIBUTES);
    if (tid <= 0)
      return ESRCH;
  }
  long pid = midland_syscall6(SYS_getpid, 0, 0, 0, 0, 0, 0);
  long r = midland_syscall6(SYS_tgkill, pid, tid, sig, 0, 0, 0);
  return (unsigned long)r > -4096UL ? (int)-r : 0;
}
