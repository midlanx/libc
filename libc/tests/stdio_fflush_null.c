// Falla 3 del stdio de LLVM libc (anexo C.15): fflush(NULL) tiene que vaciar todos los streams de
// salida abiertos (C11 7.21.5.2, POSIX fflush). LLVM libc 22.1.8 trata el NULL como un FILE y lo
// desreferencia (stdio/generic/fflush.cpp): SIGSEGV. Lo arregla libc/patches/llvm/0003 (la lista de los
// FILE abiertos, con su propio lock).
//
// Cada parte corre en un proceso hijo con plazo y sale con _exit, para que el vaciado de exit() no tape
// lo que hizo (o no hizo) fflush(NULL). Los archivos se leen con read(2).
//  1. dos fopen y stdout (redirigido a un archivo) con datos en el búfer: fflush(NULL) devuelve 0 y
//     los tres llegan al disco.
//  2. un FILE de lectura con búfer: fflush(NULL) no le cambia lo que lee después.
//  3. un FILE cerrado antes no está en la lista: fflush(NULL) no lo toca (sin uso de memoria liberada).
//  4. un hilo abre, escribe y cierra 2000 archivos mientras otro llama a fflush(NULL) 2000 veces: ni
//     caída ni cuelgue (la lista y su lock).
//  5. otro hilo tiene un FILE con flockfile y escribe en dos partes: fflush(NULL) espera a que lo suelte
//     y vacía las dos (la secuencia entre flockfile y funlockfile no se parte).
//  6. un stream cuya escritura falla (una pipe sin lector, EPIPE): fflush(NULL) devuelve EOF con errno
//     EPIPE, y vacía igual los demás.
#include <pthread.h>

#include "stdio_comun.h"

static int p1(void) {
  char a[64], b[64], o[64], got[64];
  temp_path(a, sizeof a, "ffnull-a");
  temp_path(b, sizeof b, "ffnull-b");
  temp_path(o, sizeof o, "ffnull-o");
  FILE *fa = fopen(a, "w"), *fb = fopen(b, "w");
  int ofd = open(o, O_WRONLY | O_TRUNC | O_CLOEXEC);
  if (!fa || !fb || ofd < 0)
    return 3;
  fflush(stdout);
  dup2(ofd, 1);
  fputs("archivo-a", fa);
  fprintf(fb, "archivo-%c", 'b');
  printf("stdout-sin-salto");
  step("fflush(NULL)");
  int r = fflush(nullptr);
  step("leer");
  int rc = 0;
  if (r != 0)
    rc = 10;
  else if (read_path(a, got, sizeof got) != 9 || strcmp(got, "archivo-a") != 0)
    rc = 11;
  else if (read_path(b, got, sizeof got) != 9 || strcmp(got, "archivo-b") != 0)
    rc = 12;
  else if (read_path(o, got, sizeof got) != 16 || strcmp(got, "stdout-sin-salto") != 0)
    rc = 13;
  unlink(a);
  unlink(b);
  unlink(o);
  _exit(rc);
}

static int p2(void) {
  char a[64];
  temp_path(a, sizeof a, "ffnull-r");
  int fd = open(a, O_WRONLY | O_CLOEXEC);
  (void)!write(fd, "abcdef", 6);
  close(fd);
  FILE *f = fopen(a, "r");
  unlink(a);
  if (!f || fgetc(f) != 'a')
    _exit(3);
  step("fflush(NULL) con un FILE de lectura");
  if (fflush(nullptr) != 0)
    _exit(20);
  int c = fgetc(f);
  _exit(c == 'b' ? 0 : 21);
}

static int p3(void) {
  char a[64], b[64], got[16];
  temp_path(a, sizeof a, "ffnull-c1");
  temp_path(b, sizeof b, "ffnull-c2");
  FILE *fa = fopen(a, "w"), *fb = fopen(b, "w");
  fputs("x", fa);
  fputs("y", fb);
  fclose(fa);
  // Basura en lo que era fa: si siguiera en la lista, fflush(NULL) la usaría.
  for (int i = 0; i < 64; i++)
    free(malloc(512));
  step("fflush(NULL) con un FILE ya cerrado");
  int r = fflush(nullptr);
  int rc = r != 0 ? 30 : (read_path(b, got, sizeof got) != 1 || got[0] != 'y') ? 31 : 0;
  unlink(a);
  unlink(b);
  _exit(rc);
}

enum { ROUNDS = 2000 };
static void *churn(void *a) {
  (void)a;
  char p[64];
  temp_path(p, sizeof p, "ffnull-churn");
  for (int i = 0; i < ROUNDS; i++) {
    FILE *f = fopen(p, "w");
    if (!f)
      return (void *)1;
    fprintf(f, "%d", i);
    fclose(f);
  }
  unlink(p);
  return nullptr;
}
static int p4(void) {
  pthread_t t;
  pthread_create(&t, nullptr, churn, nullptr);
  step("fflush(NULL) contra fopen/fclose en otro hilo");
  for (int i = 0; i < ROUNDS; i++)
    if (fflush(nullptr) != 0)
      _exit(40);
  void *r;
  pthread_join(t, &r);
  _exit(r ? 41 : 0);
}

static FILE *f5;
static volatile int locked5;
static void *two_parts(void *a) {
  (void)a;
  flockfile(f5);
  fputs("parte-1|", f5);
  __atomic_store_n(&locked5, 1, __ATOMIC_RELEASE);
  struct timespec d = {0, 200'000'000};
  nanosleep(&d, nullptr);
  fputs("parte-2", f5);
  funlockfile(f5);
  return nullptr;
}
static int p5(void) {
  char a[64], got[64];
  temp_path(a, sizeof a, "ffnull-lock");
  f5 = fopen(a, "w");
  pthread_t t;
  pthread_create(&t, nullptr, two_parts, nullptr);
  while (!__atomic_load_n(&locked5, __ATOMIC_ACQUIRE))
    ;
  step("fflush(NULL) con el FILE tomado por otro hilo");
  if (fflush(nullptr) != 0)
    _exit(50);
  // fflush(NULL) volvió: tuvo que esperar al funlockfile, así que las dos partes ya están.
  ssize_t n = read_path(a, got, sizeof got);
  pthread_join(t, nullptr);
  unlink(a);
  _exit(n == 15 && strcmp(got, "parte-1|parte-2") == 0 ? 0 : 51);
}

static int p6(void) {
  signal(SIGPIPE, SIG_IGN);
  int pp[2];
  if (pipe(pp) != 0)
    _exit(3);
  close(pp[0]);
  FILE *bad = fdopen(pp[1], "w");
  char a[64], got[16];
  temp_path(a, sizeof a, "ffnull-err");
  FILE *good = fopen(a, "w");
  fputs("se pierde", bad);
  fputs("llega", good);
  errno = 0;
  step("fflush(NULL) con un stream que falla");
  int r = fflush(nullptr);
  int e = errno;
  int rc = r != EOF ? 60 : e != EPIPE ? 61 : (read_path(a, got, sizeof got) != 5 || strcmp(got, "llega") != 0) ? 62 : 0;
  unlink(a);
  _exit(rc);
}

static void part(int n, const char *what, int (*fn)(void), int ms) {
  char last[96], d[64];
  int st = run_child(fn, ms, last, sizeof last);
  describe(st, d, sizeof d);
  bool ok = exited_ok(st);
  printf("%d. %s: %s%s\n", n, what, d, ok ? "" : "  <-- FALLA");
  CHECK(ok, "parte %d (%s): %s, en el paso \"%s\"", n, what, d, last);
}

int main(void) {
  part(1, "dos fopen y stdout con datos: fflush(NULL) los vacía", p1, 3000);
  part(2, "un FILE de lectura sigue leyendo bien", p2, 3000);
  part(3, "un FILE cerrado ya no está en la lista", p3, 3000);
  part(4, "fflush(NULL) contra fopen/fclose en otro hilo", p4, 20000);
  part(5, "fflush(NULL) espera al flockfile de otro hilo", p5, 3000);
  part(6, "un stream que falla: EOF, errno EPIPE, los demás vaciados", p6, 3000);
  if (failures) {
    printf("stdio_fflush_null: %d fallas\n", failures);
    return 1;
  }
  printf("stdio_fflush_null: OK\n");
  return 0;
}
