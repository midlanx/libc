// Datos por thread (pthread_key_*, tss_*) y exit() de la isla de la libc (libc/rt, en Rust), contra
// el contrato.
//
// Cada parte corre sola con `tsd N`, y así el control con LLVM libc pura muestra cada falla por
// separado (si no, la primera que se cae tapa a las otras). Sin argumentos corren todas.
//
//  1. Los destructores se repiten mientras quede un valor no nulo, hasta 4 pasadas (POSIX).
//  2. Scudo: un thread usa malloc y muere; el primer malloc del principal no puede caerse.
//  3. Una clave borrada deja de devolver valores viejos, aunque se vuelva a crear en el mismo lugar.
//  4. tss_* devuelve los valores del header (thrd_success no es 0).
//  5. exit() no corre los destructores de los datos por thread: lo mira un atexit.
//  6. Un valor puesto desde un destructor thread_local registrado ANTES del primer setspecific
//     (LLVM corre esa lista de atrás para adelante) también corre su destructor.
//  7. Scudo, tardío: el primer malloc del thread está en ese destructor thread_local.
//  8. exit() vacía stdout: un printf sin \n antes de exit tiene que llegar (C11 7.22.4.4).
// 10. exit() no se cuelga si un atexit o un destructor estático pone un valor no nulo después de
//     vaciar el gestor de C++ (auditoría del paso 2+3, Q1): con timeout de 5 s.
//  9. exit() vacía un fopen sin fclose (C11 7.22.4.4). Fue una falla conocida hasta la lista de los
//     FILE abiertos (libc/patches/llvm/0003) y el exit() de la isla que la vacía con fflush(NULL); los
//     casos completos están en tests/stdio_exit.c.
//
// El control con LLVM libc pura falla en 1, 2, 3, 4, 5, 7 y 8, y pasa la 6
// (docs/medidas/rfc/midland-tsd-auditoria.txt).

#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <threads.h>
#include <unistd.h>

static int failures;
#define CHECK(cond, ...)                                                                           \
  do {                                                                                             \
    if (!(cond)) {                                                                                 \
      printf("FALLA: " __VA_ARGS__);                                                               \
      printf("\n");                                                                                \
      failures++;                                                                                  \
    }                                                                                              \
  } while (0)

// Que el compilador no pueda borrar malloc/free (clang los elimina si el resultado no se usa, y
// así una prueba anterior "no fallaba" sin llamar nunca a Scudo).
static void *(*volatile real_malloc)(size_t) = malloc;
static void (*volatile real_free)(void *) = free;
static void touch_malloc(void) {
  char *p = real_malloc(64);
  memset(p, 0xa5, 64);
  real_free(p);
}

// Lo que registra libc++abi para el destructor de un thread_local de C++.
extern int __cxa_thread_atexit_impl(void (*)(void *), void *, void *);

// 1
static pthread_key_t key_iter;
static int iter_calls;
static void dtor_iter(void *v) {
  iter_calls++;
  pthread_setspecific(key_iter, v); // vuelve a poner su valor, como hace Scudo
}
static void *thread_iter(void *a) {
  (void)a;
  pthread_setspecific(key_iter, (void *)1);
  return nullptr;
}
static void part1(void) {
  CHECK(pthread_key_create(&key_iter, dtor_iter) == 0, "pthread_key_create");
  pthread_t t;
  pthread_create(&t, nullptr, thread_iter, nullptr);
  pthread_join(t, nullptr);
  printf("1. destructor que vuelve a poner su valor: %d pasadas\n", iter_calls);
  CHECK(iter_calls == 4, "esperaba 4 pasadas, hubo %d", iter_calls);
}

// 2
static void *thread_malloc(void *a) {
  (void)a;
  touch_malloc();
  return nullptr;
}
static void part2(void) {
  pthread_t t;
  pthread_create(&t, nullptr, thread_malloc, nullptr);
  pthread_join(t, nullptr);
  touch_malloc();
  printf("2. primer malloc del principal después de un thread con malloc: OK\n");
}

// 3
static void part3(void) {
  pthread_key_t k, k2;
  CHECK(pthread_key_create(&k, nullptr) == 0, "create");
  CHECK(pthread_setspecific(k, (void *)7) == 0, "set");
  CHECK(pthread_getspecific(k) == (void *)7, "get");
  CHECK(pthread_key_delete(k) == 0, "delete");
  CHECK(pthread_setspecific(k, (void *)8) != 0, "set sobre una clave borrada tiene que fallar");
  CHECK(pthread_key_create(&k2, nullptr) == 0, "create 2");
  printf("3. clave borrada %u, clave nueva %u (%s)\n", k, k2,
         k == k2 ? "mismo lugar: el valor viejo no puede verse" : "otro lugar");
  CHECK(pthread_getspecific(k2) == nullptr, "un valor viejo sobrevivió al delete");
}

// 4
static void part4(void) {
  tss_t s;
  CHECK(tss_create(&s, nullptr) == thrd_success, "tss_create");
  CHECK(tss_set(s, (void *)9) == thrd_success, "tss_set");
  CHECK(tss_get(s) == (void *)9, "tss_get");
  CHECK(tss_delete(s) == thrd_success, "tss_delete");
  printf("4. tss_* devuelve thrd_success (%d)\n", thrd_success);
}

// 5
static pthread_key_t key_exit;
static volatile int exit_dtor_ran;
static void dtor_exit(void *v) {
  (void)v;
  exit_dtor_ran = 1;
}
static void check_exit(void) {
  if (exit_dtor_ran) {
    printf("FALLA: exit() corrió el destructor de un dato por thread\n");
    fflush(stdout);
    _exit(1);
  }
  printf("5. exit: no corrió el destructor de los datos por thread (POSIX)\n");
}
static void part5(void) {
  CHECK(pthread_key_create(&key_exit, dtor_exit) == 0, "create exit");
  pthread_setspecific(key_exit, (void *)1);
  atexit(check_exit);
}

// 6
static pthread_key_t key_late;
static volatile int late_dtor_ran;
static void dtor_late(void *v) {
  (void)v;
  late_dtor_ran = 1;
}
static void tl_sets_value(void *a) { // hace de destructor de un thread_local
  (void)a;
  pthread_setspecific(key_late, (void *)1);
}
static void *thread_late(void *a) {
  (void)a;
  __cxa_thread_atexit_impl(tl_sets_value, nullptr, nullptr); // antes del primer setspecific
  static pthread_key_t other;
  pthread_key_create(&other, nullptr);
  pthread_setspecific(other, (void *)1); // primer set con valor: registra el recorrido
  return nullptr;
}
static void part6(void) {
  CHECK(pthread_key_create(&key_late, dtor_late) == 0, "create late");
  pthread_t t;
  pthread_create(&t, nullptr, thread_late, nullptr);
  pthread_join(t, nullptr);
  printf("6. valor puesto desde un destructor thread_local anterior: destructor %s\n",
         late_dtor_ran ? "corrió" : "NO corrió");
  CHECK(late_dtor_ran, "el destructor del valor puesto tarde no corrió");
}

// 7
static void tl_first_malloc(void *a) {
  (void)a;
  touch_malloc(); // primer malloc del thread: Scudo se inicializa acá y llama a setspecific
}
static void *thread_scudo_late(void *a) {
  (void)a;
  __cxa_thread_atexit_impl(tl_first_malloc, nullptr, nullptr);
  static pthread_key_t other;
  pthread_key_create(&other, nullptr);
  pthread_setspecific(other, (void *)1);
  return nullptr;
}
static void part7(void) {
  pthread_t t;
  pthread_create(&t, nullptr, thread_scudo_late, nullptr);
  pthread_join(t, nullptr);
  touch_malloc();
  printf("7. primer malloc del thread en un destructor thread_local, después malloc en el "
         "principal: OK\n");
}

// 8
static void part8(void) {
  int p[2];
  if (pipe(p) != 0) {
    printf("FALLA: pipe\n");
    failures++;
    return;
  }
  pid_t pid = fork();
  if (pid == 0) {
    close(p[0]);
    dup2(p[1], 1);
    printf("sin-salto-de-linea"); // queda en el buffer de stdout
    exit(0);
  }
  close(p[1]);
  char buf[64] = {0};
  ssize_t n = 0, r;
  while ((r = read(p[0], buf + n, sizeof buf - 1 - n)) > 0)
    n += r;
  int st;
  waitpid(pid, &st, 0);
  printf("8. exit vació stdout: %zd B recibidos (\"%s\")\n", n, buf);
  CHECK(strcmp(buf, "sin-salto-de-linea") == 0, "exit() no vació stdout");
}

// 9
static void part9(void) {
  char path[] = "/tmp/midland-tsd-fopen-XXXXXX";
  int fd = mkstemp(path);
  if (fd < 0) {
    printf("FALLA: mkstemp\n");
    failures++;
    return;
  }
  close(fd);
  pid_t pid = fork();
  if (pid == 0) {
    FILE *f = fopen(path, "w");
    fputs("contenido", f); // sin fclose
    exit(0);
  }
  int st;
  waitpid(pid, &st, 0);
  fd = open(path, O_RDONLY);
  char buf[32] = {0};
  ssize_t n = fd >= 0 ? read(fd, buf, sizeof buf - 1) : -1;
  if (fd >= 0)
    close(fd);
  unlink(path);
  printf("9. exit vació un fopen sin fclose: %zd B en el archivo (esperaba 9, \"contenido\")\n", n);
  CHECK(n == 9 && strcmp(buf, "contenido") == 0, "exit() no vació un fopen sin fclose");
}

// 10
static pthread_key_t k10;
static void d10(void *v) { (void)v; }
static void pone_en_atexit(void) { pthread_setspecific(k10, (void *)10); }
static int en_destructor_estatico;
__attribute__((destructor)) static void pone_en_destructor(void) {
  if (en_destructor_estatico) pthread_setspecific(k10, (void *)11);
}
static void part10(void) {
  pid_t pid = fork();
  if (pid == 0) {
    pthread_key_create(&k10, d10);
    pthread_setspecific(k10, (void *)1); // registra el fin de hilo del principal en el gestor
    atexit(pone_en_atexit);
    en_destructor_estatico = 1;
    exit(0);
  }
  int st = 0, listo = 0;
  for (int i = 0; i < 500 && !listo; i++) { // hasta 5 s
    if (waitpid(pid, &st, WNOHANG) == pid) listo = 1; else usleep(10000);
  }
  if (!listo) { kill(pid, SIGKILL); waitpid(pid, &st, 0); }
  printf("10. setspecific en un atexit y en un destructor estático después de exit: %s\n",
         listo ? (WIFEXITED(st) && WEXITSTATUS(st) == 0 ? "salió (rc 0)" : "salió con error") : "COLGADO (5 s)");
#ifdef CONTROL_Q1
  // El control (meson: tsd_control_q1): la isla sin el arreglo Q1. Tiene que colgarse.
  CHECK(!listo, "control Q1: exit() no se colgó sin el arreglo; la parte 10 no discrimina");
#else
  CHECK(listo && WIFEXITED(st) && WEXITSTATUS(st) == 0, "exit() se colgó o falló (Q1)");
#endif
}

int main(int argc, char **argv) {
  prctl(PR_SET_DUMPABLE, 0, 0, 0, 0); // los controles se caen a propósito: sin core
  int only = argc > 1 ? atoi(argv[1]) : 0;
  // La 5 va al final: deja un atexit que mira la salida.
  struct {
    int n;
    void (*f)(void);
  } parts[] = {{1, part1}, {2, part2}, {3, part3}, {4, part4},
               {6, part6}, {7, part7}, {8, part8}, {9, part9}, {10, part10}, {5, part5}};
  for (unsigned i = 0; i < sizeof parts / sizeof parts[0]; i++)
    if (!only || only == parts[i].n)
      parts[i].f();
  if (failures) {
    printf("%d fallas\n", failures);
    return 1;
  }
  printf("OK\n");
  return 0;
}
