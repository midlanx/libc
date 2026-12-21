// Sonda del stdio para el PoC de Mesa (spec del lock recursivo del FILE, fase 1): ¿radv pierde datos
// porque exit() no vacía los FILE abiertos o porque fflush(NULL) no vacía todos?
//
// Se enlaza con --wrap delante de un binario de radv (vk_render): cada FILE que se crea (fopen,
// fdopen, open_memstream, popen) queda anotado con su ruta, su modo y el tamaño del archivo al abrirlo;
// fclose/pclose lo marcan cerrado; fwrite, fputs, fputc, fprintf y vfprintf suman los bytes que el
// programa le dio al stdio por ese FILE; fflush cuenta las llamadas con NULL.
//
// El informe sale en un atexit registrado desde un constructor, antes que nadie: los atexit corren al
// revés, así que corre después de los de Mesa (el fclose del atexit de u_trace, por ejemplo) y antes
// del vaciado de stdin/stdout/stderr del exit() de la isla, que no toca los demás. Para cada FILE
// que sigue abierto dice cuántos bytes le dieron por el stdio y cuántos llegaron al archivo: la
// diferencia es lo que exit() va a perder. El informe usa write(2) y snprintf, nunca un FILE.
//
// SONDA_CONTROL=<ruta>: el control. La sonda misma abre <ruta> con fopen, escribe 100 B con fprintf y
// no la cierra: tiene que verse como pérdida (100 B pendientes, 0 en disco al salir).
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

FILE *__real_fopen(const char *, const char *);
FILE *__real_fdopen(int, const char *);
FILE *__real_open_memstream(char **, size_t *);
FILE *__real_popen(const char *, const char *);
int __real_fclose(FILE *);
int __real_pclose(FILE *);
int __real_fflush(FILE *);
size_t __real_fwrite(const void *, size_t, size_t, FILE *);
int __real_fputs(const char *, FILE *);
int __real_fputc(int, FILE *);
int __real_vfprintf(FILE *, const char *, va_list);

enum { MAX = 8192 };
struct entry {
  FILE *f;
  char kind[16];
  char path[192];
  char mode[8];
  long long size_open; // -1 si no es un archivo regular
  long long stdio_bytes;
  int fd;
  bool closed;
};
static struct entry table[MAX];
static int count;
static int lost_track; // entradas que no entraron en la tabla
static long fflush_null;
static long fflush_calls;
// Un spinlock mínimo: Mesa abre y escribe desde varios hilos.
static int table_lock;
static void lock(void) {
  while (__atomic_exchange_n(&table_lock, 1, __ATOMIC_ACQUIRE))
    ;
}
static void unlock(void) { __atomic_store_n(&table_lock, 0, __ATOMIC_RELEASE); }

static void say(const char *fmt, ...) {
  char buf[512];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  if (n > (int)sizeof buf - 1)
    n = sizeof buf - 1;
  for (int off = 0; off < n;) {
    ssize_t w = write(2, buf + off, (size_t)(n - off));
    if (w <= 0)
      return;
    off += (int)w;
  }
}

static long long size_of_fd(int fd) {
  struct stat st;
  if (fd < 0 || fstat(fd, &st) != 0 || !S_ISREG(st.st_mode))
    return -1;
  return st.st_size;
}

static void track(FILE *f, const char *kind, const char *path, const char *mode) {
  if (!f)
    return;
  int fd = fileno(f);
  long long sz = size_of_fd(fd);
  lock();
  if (count == MAX) {
    lost_track++;
    unlock();
    return;
  }
  struct entry *e = &table[count++];
  *e = (struct entry){.f = f, .size_open = sz, .fd = fd};
  snprintf(e->kind, sizeof e->kind, "%s", kind);
  snprintf(e->path, sizeof e->path, "%s", path ? path : "?");
  snprintf(e->mode, sizeof e->mode, "%s", mode ? mode : "?");
  unlock();
}

// La entrada viva de f (la última: un FILE liberado se puede reusar en la misma dirección).
static struct entry *find(FILE *f) {
  for (int i = count - 1; i >= 0; i--)
    if (table[i].f == f && !table[i].closed)
      return &table[i];
  return nullptr;
}

static void add_bytes(FILE *f, long long n) {
  if (n <= 0 || f == stdout || f == stderr)
    return;
  lock();
  struct entry *e = find(f);
  if (e)
    e->stdio_bytes += n;
  unlock();
}

FILE *__wrap_fopen(const char *path, const char *mode) {
  FILE *f = __real_fopen(path, mode);
  track(f, "fopen", path, mode);
  return f;
}

FILE *__wrap_fdopen(int fd, const char *mode) {
  FILE *f = __real_fdopen(fd, mode);
  char link[64], path[192] = "?";
  snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
  ssize_t n = readlink(link, path, sizeof path - 1);
  if (n > 0)
    path[n] = 0;
  track(f, "fdopen", path, mode);
  return f;
}

FILE *__wrap_open_memstream(char **p, size_t *s) {
  FILE *f = __real_open_memstream(p, s);
  track(f, "memstream", "(memoria)", "w");
  return f;
}

FILE *__wrap_popen(const char *cmd, const char *mode) {
  FILE *f = __real_popen(cmd, mode);
  if (f) {
    // popen de la isla pasa por fdopen: la entrada ya está, se renombra.
    lock();
    struct entry *e = find(f);
    if (e) {
      snprintf(e->kind, sizeof e->kind, "popen");
      snprintf(e->path, sizeof e->path, "%s", cmd);
    }
    unlock();
    if (!e)
      track(f, "popen", cmd, mode);
  }
  return f;
}

static void mark_closed(FILE *f) {
  lock();
  struct entry *e = find(f);
  if (e)
    e->closed = true;
  unlock();
}

int __wrap_fclose(FILE *f) {
  mark_closed(f);
  return __real_fclose(f);
}

int __wrap_pclose(FILE *f) {
  mark_closed(f);
  return __real_pclose(f);
}

int __wrap_fflush(FILE *f) {
  __atomic_add_fetch(&fflush_calls, 1, __ATOMIC_RELAXED);
  if (f == nullptr) {
    __atomic_add_fetch(&fflush_null, 1, __ATOMIC_RELAXED);
    say("sonda: fflush(NULL) llamado (hoy LLVM libc desreferencia NULL)\n");
  }
  return __real_fflush(f);
}

size_t __wrap_fwrite(const void *p, size_t size, size_t n, FILE *f) {
  size_t r = __real_fwrite(p, size, n, f);
  add_bytes(f, (long long)(r * size));
  return r;
}

int __wrap_fputs(const char *s, FILE *f) {
  int r = __real_fputs(s, f);
  if (r >= 0)
    add_bytes(f, (long long)strlen(s));
  return r;
}

int __wrap_fputc(int c, FILE *f) {
  int r = __real_fputc(c, f);
  if (r != EOF)
    add_bytes(f, 1);
  return r;
}

int __wrap_vfprintf(FILE *f, const char *fmt, va_list ap) {
  int r = __real_vfprintf(f, fmt, ap);
  add_bytes(f, r);
  return r;
}

int __wrap_fprintf(FILE *f, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = __real_vfprintf(f, fmt, ap);
  va_end(ap);
  add_bytes(f, r);
  return r;
}

// Agrupa por (forma, modo, estado, directorio): Mesa abre cientos de archivos del cache con la misma
// forma. Los que siguen abiertos se listan uno por uno, con lo que tienen pendiente.
static void dir_of(const char *path, char *out, size_t n) {
  snprintf(out, n, "%s", path);
  char *slash = strrchr(out, '/');
  if (slash && slash != out)
    *slash = 0;
  // part0 … part49 del cache: un solo grupo (los dígitos, como '#').
  for (char *p = out; *p; p++)
    if (*p >= '0' && *p <= '9')
      *p = '#';
}

static void report(void) {
  lock();
  int open_left = 0;
  long long pending_total = 0;
  say("sonda: %d FILE creados (fuera de la tabla: %d); fflush: %ld llamadas, %ld con NULL\n", count,
      lost_track, fflush_calls, fflush_null);
  static bool done[MAX];
  for (int i = 0; i < count; i++) {
    if (done[i])
      continue;
    char di[192], dj[192];
    dir_of(table[i].path, di, sizeof di);
    int n = 0;
    long long bytes = 0;
    for (int j = i; j < count; j++) {
      dir_of(table[j].path, dj, sizeof dj);
      if (done[j] || table[j].closed != table[i].closed || strcmp(table[j].kind, table[i].kind) != 0 ||
          strcmp(table[j].mode, table[i].mode) != 0 || strcmp(di, dj) != 0)
        continue;
      done[j] = true;
      n++;
      bytes += table[j].stdio_bytes;
    }
    say("sonda:   %4d × %-9s %-5s %-7s stdio=%lld B  %s/\n", n, table[i].kind, table[i].mode,
        table[i].closed ? "cerrado" : "ABIERTO", bytes, di);
  }
  for (int i = 0; i < count; i++) {
    struct entry *e = &table[i];
    if (e->closed)
      continue;
    open_left++;
    long long now = size_of_fd(e->fd);
    if (e->size_open >= 0 && now >= 0) {
      long long landed = now - e->size_open;
      long long pending = e->stdio_bytes - landed;
      if (pending < 0)
        pending = 0;
      pending_total += pending;
      say("sonda:   ABIERTO %s: stdio=%lld B, en disco desde que se abrió %lld B, pendiente en el búfer %lld B%s\n",
          e->path, e->stdio_bytes, landed, pending, pending ? "  <-- exit() lo pierde" : "");
    } else {
      say("sonda:   ABIERTO %s (%s): stdio=%lld B, no es un archivo regular\n", e->path, e->kind,
          e->stdio_bytes);
    }
  }
  say("sonda: al llegar a exit(): %d FILE abiertos (sin contar stdin/stdout/stderr), %lld B pendientes\n",
      open_left, pending_total);
  unlock();
}

__attribute__((constructor)) static void sonda_init(void) {
  atexit(report);
  const char *ctl = getenv("SONDA_CONTROL");
  if (ctl && *ctl) {
    FILE *f = __wrap_fopen(ctl, "w");
    if (!f) {
      say("sonda: control: fopen(%s): %s\n", ctl, strerror(errno));
      return;
    }
    char line[101];
    memset(line, 'c', 99);
    line[99] = '\n';
    line[100] = 0;
    __wrap_fprintf(f, "%s", line); // 100 B, sin fclose: lo que se tiene que ver perdido
  }
}
