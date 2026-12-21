// pthread_getattr_np: los atributos de un thread vivo, sobre todo dónde está su stack. LLVM libc
// 22.1.8 no la tiene. La pide el runtime de Swift para los límites del stack del thread actual
// (lib/Threading/Linux.cpp, thread_get_current_stack_bounds); también Mesa y libc++ la usan si
// existe.
//
// De dónde sale el stack:
// - De un thread creado con pthread_create: LLVM libc guarda stack y stacksize en su
//   ThreadAttributes interno (src/__support/threads/thread.h), sin API. Se leen por offset, con
//   las mismas defensas que pthread_getcpuclockid (src/kernel/pthread_clock.c): offsets fijados a
//   x86_64 y a esta versión (el test kernel_stack falla ruidoso si cambian).
// - Del thread principal, que no los tiene: el mapeo "[stack]" de /proc/self/maps que contiene
//   una variable local. Crece hacia abajo hasta RLIMIT_STACK sin pisar el mapeo anterior: el
//   tamaño es ese, como en glibc.
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <sys/resource.h>
#include <unistd.h>

#ifndef __x86_64__
#error "pthread_getattr_np: los offsets de ThreadAttributes sólo están medidos en x86_64"
#endif

// Layout x86_64 de ThreadAttributes (ver pthread_clock.c): stack @8, stacksize @16.
enum { STACK_OFFSET = 8, STACKSIZE_OFFSET = 16 };

static int hexval(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  return -1;
}

// Busca en /proc/self/maps el mapeo que contiene `addr`. Devuelve 0 y llena [*start, *end), el
// final del mapeo anterior (*prev_end) y si es "[stack]"; o un errno.
static int find_mapping(uintptr_t addr, uintptr_t *start, uintptr_t *end, uintptr_t *prev_end,
                        bool *is_main_stack) {
  int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
  if (fd < 0)
    return errno;
  char buf[4096];
  size_t have = 0;
  uintptr_t last_end = 0;
  int rc = ENOENT;
  bool eof = false;
  while (!eof || have > 0) {
    if (!eof && have < sizeof buf) {
      ssize_t n = read(fd, buf + have, sizeof buf - have);
      if (n < 0 && errno == EINTR)
        continue;
      if (n < 0) {
        rc = errno;
        break;
      }
      if (n == 0)
        eof = true;
      have += (size_t)n;
    }
    size_t nl = 0;
    while (nl < have && buf[nl] != '\n')
      nl++;
    if (nl == have && !eof && have < sizeof buf)
      continue; // falta el resto de la línea
    // "inicio-fin perms offset dev inodo   ruta"
    uintptr_t s = 0, e = 0;
    size_t i = 0;
    int v;
    while (i < nl && (v = hexval(buf[i])) >= 0)
      s = s * 16 + (uintptr_t)v, i++;
    if (i < nl && buf[i] == '-')
      i++;
    while (i < nl && (v = hexval(buf[i])) >= 0)
      e = e * 16 + (uintptr_t)v, i++;
    if (addr >= s && addr < e) {
      *start = s;
      *end = e;
      *prev_end = last_end;
      *is_main_stack = nl >= 7 && __builtin_memcmp(buf + nl - 7, "[stack]", 7) == 0;
      rc = 0;
      break;
    }
    last_end = e;
    size_t used = nl < have ? nl + 1 : have;
    __builtin_memmove(buf, buf + used, have - used);
    have -= used;
  }
  close(fd);
  return rc;
}

// El stack del hilo que llama, por el mapeo de /proc/self/maps que contiene una variable local (el
// principal, y un hilo de Midland: libc/rt lo llama para ese caso).
int __midland_stack_por_mapeo(pthread_attr_t *attr);
int __midland_stack_por_mapeo(pthread_attr_t *attr) {
  volatile char here = 0;
  uintptr_t s, e, prev;
  bool main_stack;
  int rc = find_mapping((uintptr_t)&here, &s, &e, &prev, &main_stack);
  if (rc != 0)
    return rc;
  if (main_stack) {
    struct rlimit rl;
    size_t lim = getrlimit(RLIMIT_STACK, &rl) == 0 && rl.rlim_cur != RLIM_INFINITY
                     ? (size_t)rl.rlim_cur
                     : (size_t)8 << 20;
    size_t room = (size_t)(e - prev);
    size_t sz = lim < room ? lim : room;
    sz &= ~(size_t)(sysconf(_SC_PAGESIZE) - 1);
    s = e - sz;
  }
  rc = pthread_attr_init(attr);
  if (rc != 0)
    return rc;
  return pthread_attr_setstack(attr, (void *)s, (size_t)(e - s));
}

// La pública está en libc/rt (Rust, src/otros.rs): con un handle de un hilo de Midland actúa sobre
// la isla, y llama a esta sólo con handles de LLVM (contrato del gancho v2.1 §4).
int __midland_llvm_pthread_getattr_np(pthread_t thread, pthread_attr_t *attr);
int __midland_llvm_pthread_getattr_np(pthread_t thread, pthread_attr_t *attr) {
  if (thread.__attrib == nullptr)
    return ESRCH;
  // Un thread creado por pthread_create tiene stack y stacksize exactos en ThreadAttributes; el
  // mapeo de su stack no sirve: LLVM libc pone el TLS en el mismo mapeo (medido: 512 KiB pedidos,
  // 564 KiB de mapeo). El principal no los tiene (stack nulo): sale de /proc/self/maps.
  const char *ta = (const char *)thread.__attrib;
  void *stack = *(void *const volatile *)(ta + STACK_OFFSET);
  size_t size = *(const volatile size_t *)(ta + STACKSIZE_OFFSET);
  if (stack == nullptr || size == 0) {
    if (!pthread_equal(thread, pthread_self()))
      return ESRCH; // otro thread sin stack conocido: sólo se puede medir desde adentro
    return __midland_stack_por_mapeo(attr);
  }
  int rc = pthread_attr_init(attr);
  if (rc != 0)
    return rc;
  return pthread_attr_setstack(attr, stack, size);
}
