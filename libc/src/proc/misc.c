// getdtablesize y pthread_attr_setscope: dos preguntas viejas con una sola respuesta en Linux.

#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <unistd.h>

int getdtablesize(void) {
  long n = sysconf(_SC_OPEN_MAX);
  return n < 0 || n > INT_MAX ? INT_MAX : (int)n; // -1: sin límite
}

int pthread_attr_setscope(pthread_attr_t *, int scope) {
  if (scope == PTHREAD_SCOPE_SYSTEM)
    return 0;
  return scope == PTHREAD_SCOPE_PROCESS ? ENOTSUP : EINVAL;
}
