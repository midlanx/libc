// sysconf. La de LLVM libc 22.1.8 (src/unistd/linux/sysconf.cpp) sólo maneja _SC_PAGESIZE y
// devuelve 0 -- sin errno -- para CUALQUIER otro nombre, incluso inválido. Eso es peor que
// fallar: un caller que pide _SC_NPROCESSORS_ONLN recibe 0 procesadores.
//
// Decisión: reemplazar sysconf entera (el enlazador toma ésta porque midland-c va antes que
// libc.a y el miembro sysconf.o de LLVM no define ningún otro símbolo). Se conserva
// _SC_PAGESIZE (=1, de LLVM) y se agregan los nombres que faltan con numeración de glibc.
// No se puede envolver la de LLVM porque ocuparíamos el mismo símbolo.

#include <errno.h>
#include <stdbool.h>
#include <sched.h>
#include <unistd.h>

#include <sys/auxv.h>
#include <sys/resource.h>
#include <sys/syscall.h>

#include "internal/syscall_ret.h"

// Prefijo de struct sysinfo de Linux (include/uapi/linux/sysinfo.h, x86_64): sólo lo que
// usamos, con el layout exacto hasta mem_unit.
struct midland_sysinfo {
  long uptime;
  unsigned long loads[3];
  unsigned long totalram;
  unsigned long freeram;
  unsigned long sharedram;
  unsigned long bufferram;
  unsigned long totalswap;
  unsigned long freeswap;
  unsigned short procs;
  unsigned short pad;
  unsigned long totalhigh;
  unsigned long freehigh;
  unsigned int mem_unit;
  char reserved[256];  // holgura: el kernel puede crecer la struct sin romper el buffer
};

static long page_size(void) {
  unsigned long p = getauxval(AT_PAGESZ);
  return p != 0 ? (long)p : 4096;
}

// Páginas de RAM: totalram/freeram vienen en unidades de mem_unit bytes (casi siempre 1).
static long mem_pages(bool total) {
  struct midland_sysinfo si;
  if (midland_syscall(SYS_sysinfo, (long)&si, 0, 0, 0, 0, 0) < 0)
    return -1;
  unsigned long units = total ? si.totalram : si.freeram;
  unsigned long unit = si.mem_unit != 0 ? si.mem_unit : 1;
  unsigned long ps = (unsigned long)page_size();
  // units * unit / ps sin desbordar el producto intermedio.
  if (unit >= ps)
    return (long)(units * (unit / ps));
  return (long)(units / (ps / unit));
}

static long online_cpus(void) {
  cpu_set_t set;
  // sched_getaffinity devuelve el tamaño escrito del bitmap, o -1.
  if (sched_getaffinity(0, sizeof set, &set) < 0)
    return -1;
  long n = __sched_getcpucount(sizeof set, &set);
  return n > 0 ? n : 1;
}

long sysconf(int name) {
  switch (name) {
  case _SC_PAGESIZE:
    return page_size();
  case _SC_CLK_TCK:
    return 100;  // USER_HZ de Linux x86_64 es 100 y es ABI fijo hacia userspace
  case _SC_OPEN_MAX: {
    struct rlimit rl;
    if (getrlimit(RLIMIT_NOFILE, &rl) < 0)
      return -1;
    return rl.rlim_cur == RLIM_INFINITY ? -1 : (long)rl.rlim_cur;
  }
  case _SC_NPROCESSORS_CONF:
  case _SC_NPROCESSORS_ONLN:
    return online_cpus();
  case _SC_PHYS_PAGES:
    return mem_pages(true);
  case _SC_AVPHYS_PAGES:
    return mem_pages(false);
  case _SC_GETPW_R_SIZE_MAX:
    return 4096;  // una línea de /etc/passwd entra (ver src/pwd.c)
  default:
    errno = EINVAL;
    return -1;
  }
}
