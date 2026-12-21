// pthread_getcpuclockid: el reloj de CPU de un thread.
//
// El kernel codifica el reloj de CPU por thread como MAKE_THREAD_CPUCLOCK(tid, CPUCLOCK_SCHED)
// = ((~tid) << 3) | CPUCLOCK_SCHED | CPUCLOCK_PERTHREAD_MASK = (~tid << 3) | 6 (include/linux/posix-timers.h; los valores
// están en internal/kernel_abi.h y los verifica uapi_fuente), así que alcanza con saber el tid.
//
// Decisión: el tid de un pthread_t arbitrario. En LLVM libc 22.1.8 pthread_t es { void *attrib }
// y apunta a un ThreadAttributes C++ interno (src/__support/threads/thread.h) sin API para
// leer el tid. Opciones: (a) sólo el thread que llama: robusto, pero Mesa lo usa sobre OTROS
// threads (util_queue_get_thread_time_nano, HUD y contadores de radeonsi/r600; radv no lo usa);
// (b) leer ThreadAttributes::tid por su offset. Se hace (b) para otros threads, con tres
// defensas: el offset (52) está fijado a x86_64 y a esta versión de LLVM libc (static_assert de
// arquitectura; el test kernel_cpuclock falla ruidoso si un bump de LLVM lo mueve); un tid <= 0
// se rechaza (tid -1 daría pid 0 = "el thread actual"); y el kernel valida con clock_getres que
// el tid sea un thread de nuestro mismo proceso. Para el thread que llama no se lee nada: gettid.
#include <errno.h>
#include <pthread.h>
#include <sys/syscall.h>
#include <time.h>

#include "internal/kernel_abi.h"
#include "internal/syscall_ret.h"

#ifndef __x86_64__
#error "pthread_getcpuclockid: el offset de ThreadAttributes::tid sólo está medido en x86_64"
#endif

// Layout x86_64 de ThreadAttributes: detach_state u32 @0, stack @8, stacksize @16, guardsize @24,
// tls @32, tls_size @40, owned_stack u8 @48, tid int @52.
enum { TID_OFFSET_IN_THREAD_ATTRIBUTES = 52 };

static clockid_t thread_cpuclock(int tid) {
  return (clockid_t)((~(unsigned int)tid << 3) | MIDLAND_CPUCLOCK_SCHED | MIDLAND_CPUCLOCK_PERTHREAD_MASK);
}

// La pública está en libc/rt (Rust, src/otros.rs): con un handle de un hilo de Midland actúa sobre
// la isla, y llama a esta sólo con handles de LLVM (contrato del gancho v2.1 §4).
int __midland_llvm_pthread_getcpuclockid(pthread_t thread, clockid_t *clockid);
int __midland_llvm_pthread_getcpuclockid(pthread_t thread, clockid_t *clockid) {
  if (thread.__attrib == nullptr)
    return ESRCH;
  int tid;
  if (pthread_equal(thread, pthread_self())) {
    tid = (int)midland_syscall6(SYS_gettid, 0, 0, 0, 0, 0, 0);
  } else {
    tid = *(const volatile int *)((const char *)thread.__attrib + TID_OFFSET_IN_THREAD_ATTRIBUTES);
    if (tid <= 0)
      return ESRCH;
  }
  clockid_t cid = thread_cpuclock(tid);
  struct timespec res;
  long r = midland_syscall6(SYS_clock_getres, cid, (long)&res, 0, 0, 0, 0);
  if (r < 0)
    return (int)-r == EINVAL ? ESRCH : (int)-r;
  *clockid = cid;
  return 0;
}
