// Lo del ABI del kernel que la libc copia o escribe a mano y que NO sale de un header UAPI instalado, contra el FUENTE
// del kernel fijado: argv[1] es la raíz del árbol (el mismo del que sale 'make headers_install'; 'just libc' lo pasa)
// y argv[2], libc/rt/src/abi.rs (las constantes de la isla en Rust). Cubre:
//  - MNT_*, UMOUNT_NOFOLLOW, MSG_* y SOCK_*: del kernel pero en headers que no se instalan (include/linux/fs.h,
//    socket.h, net.h).
//  - DT_*: el d_type de getdents64, en include/linux/fs_dirent.h ("MUST NOT change": es ABI).
//  - El tamaño del sigset (MIDLAND_KERNEL_SIGSETSIZE) contra _NSIG de arch/x86/include/asm/signal.h: el kernel
//    compara sigsetsize con su sizeof(sigset_t) = _NSIG / 8, no con el de la asm/signal.h INSTALADA (el sigset viejo,
//    de NSIG 32), así que ese header no sirve para medirlo.
//  - MAX_ERRNO, CPUCLOCK_* y TASK_COMM_LEN (include/linux/, no UAPI) y el NSIG de la isla (abi.rs).
// Sin árbol, sale con 77 (SKIP) y lo dice: un test que no puede correr nunca cuenta como OK.
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/socket.h>

#include "internal/kernel_abi.h"

struct item {
  const char *archivo;  // dentro del árbol del kernel
  const char *nombre;   // en el kernel
  long long valor;      // el de la libc
};

// El kernel define SOCK_CLOEXEC y SOCK_NONBLOCK como O_CLOEXEC y O_NONBLOCK: se resuelven con los de la libc, que
// salen del UAPI (linux/fcntl.h).
static const struct item resueltos[] = {{"", "O_CLOEXEC", O_CLOEXEC}, {"", "O_NONBLOCK", O_NONBLOCK}};

#define I(f, n) {f, #n, (long long)(n)}
#define J(f, n, v) {f, #n, (long long)(v)}
static const struct item items[] = {
    I("include/linux/fs.h", MNT_FORCE),
    I("include/linux/fs.h", MNT_DETACH),
    I("include/linux/fs.h", MNT_EXPIRE),
    I("include/linux/fs.h", UMOUNT_NOFOLLOW),
    I("include/linux/socket.h", AF_NETLINK),
    I("include/linux/socket.h", AF_PACKET),
    I("include/linux/socket.h", MSG_TRUNC),
    I("include/linux/socket.h", MSG_NOSIGNAL),
    I("include/linux/socket.h", MSG_DONTWAIT),
    I("include/linux/socket.h", MSG_CMSG_CLOEXEC),
    I("include/linux/net.h", SOCK_CLOEXEC),
    I("include/linux/net.h", SOCK_NONBLOCK),
    I("include/linux/fs_dirent.h", DT_UNKNOWN),
    I("include/linux/fs_dirent.h", DT_FIFO),
    I("include/linux/fs_dirent.h", DT_CHR),
    I("include/linux/fs_dirent.h", DT_DIR),
    I("include/linux/fs_dirent.h", DT_BLK),
    I("include/linux/fs_dirent.h", DT_REG),
    I("include/linux/fs_dirent.h", DT_LNK),
    I("include/linux/fs_dirent.h", DT_SOCK),
    // El sigset del kernel mide _NSIG / 8 bytes.
    J("arch/x86/include/asm/signal.h", _NSIG, MIDLAND_KERNEL_SIGSETSIZE * 8),
    J("include/linux/err.h", MAX_ERRNO, MIDLAND_MAX_ERRNO),
    J("include/linux/posix-timers_types.h", CPUCLOCK_SCHED, MIDLAND_CPUCLOCK_SCHED),
    J("include/linux/posix-timers_types.h", CPUCLOCK_PERTHREAD_MASK, MIDLAND_CPUCLOCK_PERTHREAD_MASK),
};

// Las constantes de la isla (libc/rt/src/abi.rs): `pub const <rust>: tipo = valor;` contra el <kernel> del <archivo>.
struct item_rust {
  const char *archivo;
  const char *kernel;
  const char *rust;
};
static const struct item_rust items_rust[] = {
    {"arch/x86/include/asm/signal.h", "_NSIG", "NSIG"},
    {"include/linux/sched.h", "TASK_COMM_LEN", "TASK_COMM_LEN"},
    {"include/linux/posix-timers_types.h", "CPUCLOCK_SCHED", "CPUCLOCK_SCHED"},
    {"include/linux/posix-timers_types.h", "CPUCLOCK_PERTHREAD_MASK", "CPUCLOCK_PERTHREAD_MASK"},
};

// Texto que el código de la libc o de la isla da por cierto y que no es un número suelto: tiene que estar en el fuente
// (con los blancos colapsados), o el kernel cambió lo que se copió.
struct fragmento {
  const char *archivo;
  const char *texto;
  const char *porque;
};
static const struct fragmento fragmentos[] = {
    {"arch/x86/include/asm/signal.h", "# define _NSIG_BPW 64", "x86_64: palabras de 64 bits"},
    {"arch/x86/include/asm/signal.h", "#define _NSIG_WORDS (_NSIG / _NSIG_BPW)", "_NSIG_WORDS"},
    {"arch/x86/include/asm/signal.h", "unsigned long sig[_NSIG_WORDS];", "sigset_t = _NSIG / 64 palabras"},
    {"kernel/signal.c", "if (sigsetsize != sizeof(sigset_t))", "rt_sigprocmask y rt_sigsuspend piden sizeof(sigset_t)"},
    {"include/linux/stat.h", "#define UTIME_NOW ((1l << 30) - 1l)", "UTIME_NOW de <sys/stat.h>"},
    {"include/linux/stat.h", "#define UTIME_OMIT ((1l << 30) - 2l)", "UTIME_OMIT de <sys/stat.h>"},
    {"fs/signalfd.c", "if (sizemask != sizeof(sigset_t))", "signalfd4 pide sizeof(sigset_t)"},
    {"include/linux/posix-timers.h", "return ((~pid) << 3) | clock;", "make_process_cpuclock: (~pid) << 3"},
    {"include/linux/posix-timers.h", "return make_process_cpuclock(tid, clock | CPUCLOCK_PERTHREAD_MASK);",
     "make_thread_cpuclock: con CPUCLOCK_PERTHREAD_MASK"},
};

static void salta_blancos(const char **p) {
  while (**p == ' ' || **p == '\t')
    (*p)++;
}

// Un número (o un nombre de `resueltos`) al comienzo de p, o -3 si no es ninguno; -1 si no hay nada.
static long long numero_o_nombre(const char *p) {
  char *fin;
  long long v = (long long)strtoull(p, &fin, 0);
  if (fin != p)
    return v;
  for (unsigned i = 0; i < sizeof resueltos / sizeof resueltos[0]; i++) {
    size_t m = strlen(resueltos[i].nombre);
    if (strncmp(p, resueltos[i].nombre, m) == 0 && (p[m] == '\0' || p[m] == ' ' || p[m] == '\t' || p[m] == '\n'))
      return resueltos[i].valor;
  }
  return -3;
}

// El valor de `nombre` en el archivo: la primera línea `#define nombre valor` o `nombre = valor,` (un enum), o -1 si no
// está (los valores de acá son no negativos). Con `rust`, la línea `pub const nombre: tipo = valor;`.
static long long valor_en_fuente(const char *ruta, const char *nombre, bool rust) {
  FILE *f = fopen(ruta, "r");
  if (f == nullptr) {
    printf("FALLA: no se puede abrir %s\n", ruta);
    return -2;
  }
  char linea[512];
  size_t n = strlen(nombre);
  long long v = -1;
  while (fgets(linea, sizeof linea, f) != nullptr) {
    const char *p = linea;
    salta_blancos(&p);
    if (rust) {
      if (strncmp(p, "pub const", 9) != 0)
        continue;
      p += 9;
      salta_blancos(&p);
      if (strncmp(p, nombre, n) != 0 || p[n] != ':')
        continue;
      p = strchr(p, '=');
      if (p == nullptr)
        continue;
      p++;
    } else if (*p == '#') {
      p++;
      salta_blancos(&p);
      if (strncmp(p, "define", 6) != 0)
        continue;
      p += 6;
      salta_blancos(&p);
      if (strncmp(p, nombre, n) != 0 || (p[n] != ' ' && p[n] != '\t'))
        continue;
      p += n;
    } else {
      if (strncmp(p, nombre, n) != 0)
        continue;
      p += n;
      salta_blancos(&p);
      if (*p != '=')
        continue;
      p++;
    }
    salta_blancos(&p);
    v = numero_o_nombre(p);
    break;
  }
  fclose(f);
  return v;
}

// ¿El archivo tiene el texto, con los blancos (espacios, tabs, saltos de línea) colapsados a un espacio?
static int tiene_texto(const char *ruta, const char *texto) {
  FILE *f = fopen(ruta, "r");
  if (f == nullptr)
    return -1;
  size_t cap = 1 << 20, len = 0;
  char *buf = malloc(cap);
  if (buf == nullptr) {
    fclose(f);
    return -1;
  }
  int c, blanco = 0;
  while ((c = fgetc(f)) != EOF) {
    if (c == ' ' || c == '\t' || c == '\n') {
      blanco = 1;
      continue;
    }
    if (blanco && len > 0)
      buf[len++] = ' ';
    blanco = 0;
    if (len + 2 >= cap) {
      cap *= 2;
      char *nuevo = realloc(buf, cap);
      if (nuevo == nullptr) {
        free(buf);
        fclose(f);
        return -1;
      }
      buf = nuevo;
    }
    buf[len++] = (char)c;
  }
  buf[len] = '\0';
  fclose(f);
  int r = strstr(buf, texto) != nullptr;
  free(buf);
  return r;
}

int main(int argc, char **argv) {
  if (argc < 3 || argv[2][0] == '\0') {
    printf("FALLA: falta la ruta de libc/rt/src/abi.rs (argv[2])\n");
    return 1;
  }
  if (argv[1][0] == '\0') {
    printf("SKIP: sin el árbol del kernel (-Dkernel_src, o MIDLANX_LINUX en 'just libc'): no se pudo comparar\n");
    return 77;
  }
  int fallas = 0;
  char ruta[1024];
  for (unsigned i = 0; i < sizeof items / sizeof items[0]; i++) {
    snprintf(ruta, sizeof ruta, "%s/%s", argv[1], items[i].archivo);
    long long k = valor_en_fuente(ruta, items[i].nombre, false);
    if (k != items[i].valor) {
      printf("FALLA: %s: la libc dice %#llx, %s dice %#llx (-1: sin definir, -2: sin archivo, -3: no se pudo resolver)\n",
             items[i].nombre, items[i].valor, items[i].archivo, k);
      fallas++;
    }
  }
  for (unsigned i = 0; i < sizeof items_rust / sizeof items_rust[0]; i++) {
    snprintf(ruta, sizeof ruta, "%s/%s", argv[1], items_rust[i].archivo);
    long long k = valor_en_fuente(ruta, items_rust[i].kernel, false);
    long long r = valor_en_fuente(argv[2], items_rust[i].rust, true);
    if (k < 0 || r != k) {
      printf("FALLA: %s de la isla (abi.rs) dice %lld, %s de %s dice %lld (-1: sin definir, -2: sin archivo, -3: no se "
             "pudo resolver)\n",
             items_rust[i].rust, r, items_rust[i].kernel, items_rust[i].archivo, k);
      fallas++;
    }
  }
  for (unsigned i = 0; i < sizeof fragmentos / sizeof fragmentos[0]; i++) {
    snprintf(ruta, sizeof ruta, "%s/%s", argv[1], fragmentos[i].archivo);
    if (tiene_texto(ruta, fragmentos[i].texto) != 1) {
      printf("FALLA: %s ya no tiene \"%s\" (%s)\n", fragmentos[i].archivo, fragmentos[i].texto, fragmentos[i].porque);
      fallas++;
    }
  }
  if (fallas != 0)
    return 1;
  printf("uapi_fuente: %zu copias de la libc, %zu constantes de la isla y %zu fragmentos iguales al fuente del kernel en "
         "%s\n",
         sizeof items / sizeof items[0], sizeof items_rust / sizeof items_rust[0],
         sizeof fragmentos / sizeof fragmentos[0], argv[1]);
  return 0;
}
