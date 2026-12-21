// Falla 2 del stdio de LLVM libc (anexo C.15): exit() tiene que vaciar todos los streams abiertos
// (C11 7.22.4.4, POSIX exit). LLVM libc 22.1.8 no lleva la lista de los FILE abiertos, así que el
// exit() de la isla (libc/rt) vaciaba sólo stdin, stdout y stderr: lo escrito en un fopen sin fclose se
// perdía (0 B, medido). Lo arregla libc/patches/llvm/0003 (la lista) y el exit() de la isla, que ahora
// vacía todos.
//
// Cada caso corre en un proceso hijo que escribe y sale sin fclose; el padre lee el archivo con read(2).
//  1. fopen "w" + fputs, exit(0).
//  2. lo mismo, saliendo con return desde main (crt1 llama a exit).
//  3. fdopen de un open(2) + fprintf, exit.
//  4. fopencookie: su función de escritura corre en el exit.
//  5. fopen "a" con 5000 B (más que el búfer de 1024): llegan todos.
//  6. el hilo que llama a exit tiene el FILE tomado con flockfile: se vacía igual (el lock es suyo).
//  7. otro hilo tiene el FILE tomado y está dormido: exit no se cuelga (vacía sin el lock, como glibc
//     en _IO_cleanup) y lo escrito antes llega.
//  8. _exit no vacía (POSIX): el archivo queda vacío. Es el control de que el vaciado es el de exit.
#include <pthread.h>
#include <sys/stat.h>

#include "stdio_comun.h"

static char path[64];
static const char *self_exe;

static int c1(void) {
  FILE *f = fopen(path, "w");
  fputs("uno", f);
  exit(0);
}

static int c2(void) {
  char *av[] = {(char *)self_exe, "return-main", path, nullptr};
  execv("/proc/self/exe", av);
  return 98;
}

static int c3(void) {
  int fd = open(path, O_WRONLY | O_TRUNC | O_CLOEXEC);
  FILE *f = fdopen(fd, "w");
  fprintf(f, "tres-%d", 3);
  exit(0);
}

static int cookie_fd;
static ssize_t cookie_write(void *c, const char *buf, size_t n) {
  (void)c;
  return write(cookie_fd, buf, n);
}
static int c4(void) {
  cookie_fd = open(path, O_WRONLY | O_TRUNC | O_CLOEXEC);
  cookie_io_functions_t io = {.write = cookie_write};
  FILE *f = fopencookie(nullptr, "w", io);
  fputs("cuatro", f);
  exit(0);
}

static int c5(void) {
  FILE *f = fopen(path, "a");
  for (int i = 0; i < 500; i++)
    fputs("cinco-5000", f); // 10 B × 500
  exit(0);
}

static int c6(void) {
  FILE *f = fopen(path, "w");
  flockfile(f);
  fputs("seis", f);
  exit(0); // con el lock tomado por este mismo hilo
}

static FILE *f7;
static volatile int locked7;
static void *holder(void *a) {
  (void)a;
  flockfile(f7);
  __atomic_store_n(&locked7, 1, __ATOMIC_RELEASE);
  for (;;) {
    struct timespec d = {1, 0};
    nanosleep(&d, nullptr);
  }
}
static int c7(void) {
  f7 = fopen(path, "w");
  fputs("siete", f7);
  pthread_t t;
  pthread_create(&t, nullptr, holder, nullptr);
  while (!__atomic_load_n(&locked7, __ATOMIC_ACQUIRE))
    ;
  exit(0);
}

static int c8(void) {
  FILE *f = fopen(path, "w");
  fputs("ocho", f);
  _exit(0);
}

static void check_case(int n, const char *what, int (*fn)(void), const char *want) {
  temp_path(path, sizeof path, "stdio-exit");
  char last[96], d[64], got[8192];
  int st = run_child(fn, 3000, last, sizeof last);
  describe(st, d, sizeof d);
  ssize_t len = read_path(path, got, sizeof got);
  unlink(path);
  bool ok = exited_ok(st) && len == (ssize_t)strlen(want) && strcmp(got, want) == 0;
  printf("%d. %s: %s, %zd B en el archivo (esperaba %zu)%s\n", n, what, d, len, strlen(want),
         ok ? "" : "  <-- FALLA");
  CHECK(ok, "caso %d (%s): %s, %zd B", n, what, d, len);
}

int main(int argc, char **argv) {
  self_exe = argv[0];
  if (argc == 3 && strcmp(argv[1], "return-main") == 0) {
    FILE *f = fopen(argv[2], "w");
    fputs("dos", f);
    return 0; // sin fclose: crt1 llama a exit(0)
  }
  char cinco[5001];
  for (int i = 0; i < 500; i++)
    memcpy(cinco + i * 10, "cinco-5000", 10);
  cinco[5000] = 0;
  check_case(1, "fopen + fputs, exit(0)", c1, "uno");
  check_case(2, "fopen + fputs, return desde main", c2, "dos");
  check_case(3, "fdopen + fprintf, exit(0)", c3, "tres-3");
  check_case(4, "fopencookie + fputs, exit(0)", c4, "cuatro");
  check_case(5, "fopen \"a\" con 5000 B, exit(0)", c5, cinco);
  check_case(6, "el que sale tiene el FILE con flockfile", c6, "seis");
  check_case(7, "otro hilo tiene el FILE tomado y duerme", c7, "siete");
  check_case(8, "_exit no vacía (control)", c8, "");
  if (failures) {
    printf("stdio_exit: %d fallas\n", failures);
    return 1;
  }
  printf("stdio_exit: OK\n");
  return 0;
}
