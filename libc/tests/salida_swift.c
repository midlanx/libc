// La salida de `print` de Swift por la isla en Rust (#35, anexo C.15 del RFC 0001, opción 2;
// libc/rt/src/salida.rs). Las tres funciones que el parche patches/swift/0004 (de core/swift) pone en lugar de los
// stubs de stdio del runtime de Swift, probadas contra el kernel real con fd 1 redirigido a una pipe:
//
//   1 un print es un write   entre lock y unlock nada sale; al cerrar el de afuera sale todo junto
//   2 lock anidado           (dump dentro de print) sólo el unlock de afuera vacía
//   3 write sin lock         sale enseguida
//   4 línea de 10 000 B      más grande que el búfer: sale completa y en orden, por una pipe de 4096 B
//                            que lee otro hilo
//   5 dos hilos              2 x 2000 líneas de 100 B por una pipe: ninguna rota ni repetida
//   6 salida no bloqueante   la pipe llena con O_NONBLOCK (EAGAIN): espera con poll y no pierde nada
//   7 unlock sin lock        aborta ruidoso (SIGABRT), no corrompe nada
//   8 error de write         fd 1 cerrado: no cuelga y avisa una vez por stderr
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern void midland_swift_stdout_lock(void);
extern void midland_swift_stdout_unlock(void);
extern size_t midland_swift_stdout_write(const void *p, size_t n);

#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FALLA %s:%d: ", __FILE__, __LINE__); \
  fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); exit(1); } } while (0)

static int rd, wr; // la pipe; fd 1 es su extremo de escritura

static void tapar_1(void) { // si fd 1 está cerrado, que pipe() no lo tome para sí
  if (fcntl(1, F_GETFD) == -1) CHECK(open("/dev/null", O_WRONLY) == 1, "fd 1");
}

static void armar(int flags) {
  tapar_1();
  int p[2];
  CHECK(pipe2(p, flags) == 0, "pipe2: %s", strerror(errno));
  rd = p[0]; wr = p[1];
  CHECK(dup2(wr, 1) == 1, "dup2");
}

static void desarmar(void) { close(rd); close(wr); }

static void put(const char *s) { midland_swift_stdout_write(s, strlen(s)); }

static ssize_t leer_ya(char *b, size_t n) { // sin esperar: -1/EAGAIN si no hay nada
  int fl = fcntl(rd, F_GETFL);
  fcntl(rd, F_SETFL, fl | O_NONBLOCK);
  ssize_t r = read(rd, b, n);
  fcntl(rd, F_SETFL, fl);
  return r;
}

static void esperar_ms(long ms) { struct timespec t = { 0, ms * 1000000L }; nanosleep(&t, nullptr); }

static void t_un_write(void) {
  armar(0);
  char b[64];
  midland_swift_stdout_lock();
  put("hola");
  put(" ");
  put("mundo");
  put("\n");
  CHECK(leer_ya(b, sizeof b) == -1 && errno == EAGAIN, "salió algo antes del unlock");
  midland_swift_stdout_unlock();
  ssize_t r = leer_ya(b, sizeof b);
  CHECK(r == 11 && memcmp(b, "hola mundo\n", 11) == 0, "el unlock no sacó la línea (r=%zd)", r);
  CHECK(leer_ya(b, sizeof b) == -1, "salió de más");
  // anidado
  midland_swift_stdout_lock();
  midland_swift_stdout_lock();
  put("a");
  midland_swift_stdout_unlock();
  CHECK(leer_ya(b, sizeof b) == -1 && errno == EAGAIN, "el unlock de adentro vació el búfer");
  put("b\n");
  midland_swift_stdout_unlock();
  r = leer_ya(b, sizeof b);
  CHECK(r == 3 && memcmp(b, "ab\n", 3) == 0, "el anidado: r=%zd", r);
  // sin lock: sale ya
  put("ya");
  r = leer_ya(b, sizeof b);
  CHECK(r == 2 && memcmp(b, "ya", 2) == 0, "write sin lock no salió enseguida (r=%zd)", r);
  desarmar();
}

static void *lee_todo(void *arg);

// La línea larga sale en varios write(2) bloqueantes; si el mismo hilo lee después, la pipe tiene que
// tener lugar para toda la línea, y eso no está garantizado: con el usuario por encima de
// fs.pipe-user-pages-soft (16384 páginas, sumando sus pipes) el kernel da pipes de 2 páginas (8192 B), y
// el write se trababa en anon_pipe_write (medido: 9 de 200 colgadas ya en 5cb0620, 11 de 200 después;
// docs/medidas/rfc/midland-salida-swift-cuelgue.txt). Por eso lee otro hilo, como en una salida de
// verdad, y la pipe se achica a una página: el caso que colgaba pasa siempre, no de vez en cuando.
static void t_larga(void) {
  armar(0);
  CHECK(fcntl(wr, F_SETPIPE_SZ, 4096) == 4096 && fcntl(wr, F_GETPIPE_SZ) == 4096, "F_SETPIPE_SZ: %s", strerror(errno));
  enum { N = 10000 };
  static char l[N + 1];
  memset(l, 'x', N);
  pthread_t rt;
  CHECK(pthread_create(&rt, nullptr, lee_todo, nullptr) == 0, "pthread_create");
  midland_swift_stdout_lock();
  put("largo:");
  midland_swift_stdout_write(l, N); // más que el búfer: sale directo
  put("\n");
  midland_swift_stdout_unlock();
  close(1); close(wr); // las dos puntas de escritura: el lector ve EOF
  void *res;
  pthread_join(rt, &res);
  char *b = res;
  size_t got = strlen(b);
  CHECK(got == N + 7 && memcmp(b, "largo:", 6) == 0 && b[N + 6] == '\n', "la línea larga salió rota (%zu B)", got);
  for (int i = 6; i < N + 6; i++) CHECK(b[i] == 'x', "byte %d", i);
  free(b);
  close(rd);
}

static void *escribe(void *arg) {
  long h = (long)arg;
  char l[160];
  for (int i = 0; i < 2000; i++) {
    int n = snprintf(l, sizeof l, "hilo %ld linea %d ", h, i);
    memset(l + n, 'y', 100);
    l[n + 100] = '\n';
    midland_swift_stdout_lock();
    midland_swift_stdout_write(l, (size_t)n); // como print: las partes y el terminador por separado
    midland_swift_stdout_write(l + n, 100);
    midland_swift_stdout_write("\n", 1);
    midland_swift_stdout_unlock();
  }
  return nullptr;
}

static void *lee_todo(void *arg) { // lee la pipe hasta que se cierran todas las escrituras
  (void)arg;
  size_t cap = 1 << 20, n = 0;
  char *b = malloc(cap);
  for (;;) {
    if (n == cap) b = realloc(b, cap *= 2);
    ssize_t r = read(rd, b + n, cap - n);
    if (r <= 0) break;
    n += (size_t)r;
  }
  b = realloc(b, n + 1); b[n] = 0;
  return b;
}

static void t_hilos(void) {
  armar(0);
  pthread_t rt, w[2];
  CHECK(pthread_create(&rt, nullptr, lee_todo, nullptr) == 0, "pthread_create");
  for (long i = 0; i < 2; i++) CHECK(pthread_create(&w[i], nullptr, escribe, (void *)i) == 0, "pthread_create");
    for (int i = 0; i < 2; i++) pthread_join(w[i], nullptr);
  close(1); close(wr); // las dos puntas de escritura: el lector ve EOF
    void *res; pthread_join(rt, &res);
  char *s = res;
  static char visto[2][2000];
  int lineas = 0;
  for (char *p = s, *e; *p; p = e + 1) {
    e = strchr(p, '\n');
    CHECK(e, "una línea sin salto al final");
    *e = 0;
    long h; int i, n;
    CHECK(sscanf(p, "hilo %ld linea %d %n", &h, &i, &n) == 2 && (h == 0 || h == 1) && i >= 0 && i < 2000, "línea rota: '%.40s'", p);
    CHECK(strlen(p + n) == 100 && strspn(p + n, "y") == 100, "línea rota (cola): '%.40s'", p);
    CHECK(!visto[h][i], "repetida: hilo %ld línea %d", h, i);
    visto[h][i] = 1; lineas++;
  }
  CHECK(lineas == 4000, "líneas: %d de 4000", lineas);
  free(s);
  close(rd);
}

static void *lee_tarde(void *arg) { // espera 300 ms con la pipe llena y recién ahí lee, de a poco
  size_t *tot = arg, n = 0;
  esperar_ms(300);
  char b[4096];
  for (;;) {
    ssize_t r = read(rd, b, sizeof b);
    if (r <= 0) break;
    for (ssize_t i = 0; i < r; i++) CHECK(b[i] == "0123456789abcdef"[(n + (size_t)i) % 16], "byte %zu cambió", n + (size_t)i);
    n += (size_t)r;
  }
  *tot = n;
  return nullptr;
}

static void t_no_bloqueante(void) {
  armar(0);
  int fl = fcntl(1, F_GETFL); // O_NONBLOCK en la descripción de fd 1: es la misma que la de wr
  CHECK(fcntl(1, F_SETFL, fl | O_NONBLOCK) == 0, "F_SETFL");
  enum { N = 400000 }; // 6 veces el tamaño de la pipe (64 KiB): se llena y da EAGAIN
  char *b = malloc(N);
  for (int i = 0; i < N; i++) b[i] = "0123456789abcdef"[i % 16];
  size_t tot = 0;
  pthread_t rt;
  CHECK(pthread_create(&rt, nullptr, lee_tarde, &tot) == 0, "pthread_create");
  midland_swift_stdout_lock();
  size_t r = midland_swift_stdout_write(b, N);
  midland_swift_stdout_unlock();
  CHECK(r == N, "write devolvió %zu", r);
  close(1); close(wr);
  pthread_join(rt, nullptr);
  CHECK(tot == N, "llegaron %zu de %d B (se perdió salida con EAGAIN)", tot, N);
  free(b);
  close(rd);
}

static void t_unlock_sin_lock(void) {
  pid_t p = fork();
  CHECK(p >= 0, "fork");
  if (p == 0) {
    int dn = open("/dev/null", O_WRONLY);
    dup2(dn, 2); // el aviso no ensucia el log
    midland_swift_stdout_unlock();
    _exit(0);
  }
  int st;
  CHECK(waitpid(p, &st, 0) == p, "waitpid");
  CHECK(WIFSIGNALED(st) && WTERMSIG(st) == SIGABRT, "unlock sin lock no abortó (st=0x%x)", st);
}

static void t_error(void) {
  pid_t p = fork();
  CHECK(p >= 0, "fork");
  if (p == 0) {
    int e[2];
    tapar_1();
    if (pipe(e) != 0) _exit(2);
    dup2(e[1], 2);
    close(1);
    put("uno\n"); // EBADF: no cuelga, avisa
    put("dos\n"); // y el segundo aviso no se repite
    close(e[1]); // (dup2 dejó otra en fd 2: la cerramos para ver EOF)
    close(2);
    char b[256]; ssize_t r = read(e[0], b, sizeof b - 1);
    if (r <= 0) _exit(3);
    b[r] = 0;
    char *a = strstr(b, "midland: print:");
    _exit(a && !strstr(a + 1, "midland: print:") ? 0 : 4);
  }
  int st;
  CHECK(waitpid(p, &st, 0) == p, "waitpid");
  CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "error de write: st=0x%x", st);
}

int main(void) {
  t_un_write();
  t_larga();
  t_hilos();
  t_no_bloqueante();
  t_unlock_sin_lock();
  t_error();
  fprintf(stderr, "salida_swift: OK\n");
  return 0;
}
