// Falla 1 del stdio de LLVM libc (anexo C.15): el lock del FILE tiene que ser recursivo (POSIX,
// flockfile): "the lock count", y toda función de stdio se comporta como si llamara a flockfile y a
// funlockfile. En LLVM libc 22.1.8 el File se construye con recursive=false (file.h:160) y el Mutex
// no lleva dueño ni cuenta (unix_mutex.h:21, "TODO"): flockfile y después cualquier función con lock
// en el mismo hilo se cuelga. Lo arregla libc/patches/llvm/0001 y 0002.
//
// Cada parte corre en un proceso hijo con plazo: un cuelgue es una FALLA con el paso donde se trabó.
//  1. flockfile(f) y después cada función del stdio que toma el lock, en el mismo hilo (escritura y
//     lectura, sobre un archivo w+, y sobre stdout); y flockfile anidado.
//  2. La cuenta: tres flockfile y dos funlockfile dejan el FILE tomado (otro hilo no entra); el tercer
//     funlockfile lo suelta (el otro hilo entra).
//  3. Dos hilos con flockfile + 3 fputs + funlockfile, 2000 veces cada uno, y un tercero con fputs
//     sueltos: ninguna secuencia mezclada (POSIX: 0) y ninguna línea perdida.
//  4. fork con el FILE tomado: el hijo es una copia del hilo dueño y sigue siendo el dueño (puede
//     escribir y soltarlo); el padre lo suelta después. (El dueño es la dirección del TLS del hilo,
//     no su tid: con el tid, el hijo se colgaría.)
//
// `stdio_lock medir`: el costo de fputs por llamada, un hilo y cuatro sobre el mismo FILE (sólo informa).
#include <pthread.h>

#include "stdio_comun.h"

static int part1_child(void) {
  char path[64];
  temp_path(path, sizeof path, "stdio-lock-1");
  FILE *f = fopen(path, "w+");
  unlink(path);
  if (!f)
    return 3;
  step("flockfile");
  flockfile(f);
  step("fwrite");
  fwrite("abc\n", 1, 4, f);
  step("fputs");
  fputs("def\n", f);
  step("fputc");
  fputc('g', f);
  step("putc");
  putc('\n', f);
  step("fprintf");
  fprintf(f, "%d\n", 42);
  step("fflush");
  if (fflush(f) != 0)
    return 4;
  step("ftell");
  if (ftell(f) != 13)
    return 5;
  step("ferror/feof/clearerr");
  if (ferror(f) || feof(f))
    return 6;
  clearerr(f);
  step("flockfile anidado");
  flockfile(f);
  step("fseek");
  if (fseek(f, 0, SEEK_SET) != 0)
    return 7;
  step("fgetc");
  if (fgetc(f) != 'a')
    return 8;
  step("ungetc");
  if (ungetc('a', f) != 'a')
    return 9;
  step("fgets");
  char line[16];
  if (!fgets(line, sizeof line, f) || strcmp(line, "abc\n") != 0)
    return 10;
  step("fread");
  if (fread(line, 1, 4, f) != 4 || memcmp(line, "def\n", 4) != 0)
    return 11;
  step("fscanf");
  int n = 0;
  char g[4];
  if (fscanf(f, "%1s %d", g, &n) != 2 || n != 42)
    return 12;
  step("funlockfile anidado");
  funlockfile(f);
  funlockfile(f);
  step("stdout: flockfile + printf + puts + putchar + fflush");
  flockfile(stdout);
  printf("   (1) dentro del flockfile de stdout: printf\n");
  puts("   (1) puts");
  putchar(' ');
  putchar('\n');
  fflush(stdout);
  funlockfile(stdout);
  step("fclose");
  if (fclose(f) != 0)
    return 13;
  step("fin");
  return 0;
}

static void part1(void) {
  char last[96];
  int st = run_child(part1_child, 3000, last, sizeof last);
  char d[64];
  describe(st, d, sizeof d);
  printf("1. flockfile + cada función del stdio en el mismo hilo: %s (último paso: %s)\n", d, last);
  CHECK(exited_ok(st), "el mismo hilo no pudo volver a tomar el lock del FILE (paso \"%s\", %s)", last, d);
}

// 2
static FILE *f2;
static volatile int entered;
static void *taker(void *a) {
  (void)a;
  flockfile(f2);
  __atomic_store_n(&entered, 1, __ATOMIC_RELEASE);
  funlockfile(f2);
  return nullptr;
}

static int part2_child(void) {
  f2 = fopen("/dev/null", "w");
  if (!f2)
    return 3;
  step("3 flockfile");
  flockfile(f2);
  flockfile(f2);
  flockfile(f2);
  step("2 funlockfile");
  funlockfile(f2);
  funlockfile(f2);
  pthread_t t;
  pthread_create(&t, nullptr, taker, nullptr);
  struct timespec d = {0, 200'000'000};
  nanosleep(&d, nullptr);
  step("¿entró el otro hilo con la cuenta en 1?");
  if (__atomic_load_n(&entered, __ATOMIC_ACQUIRE))
    return 20; // la cuenta no se respetó: soltó antes de tiempo
  step("3er funlockfile");
  funlockfile(f2);
  pthread_join(t, nullptr);
  if (!__atomic_load_n(&entered, __ATOMIC_ACQUIRE))
    return 21;
  step("fin");
  return 0;
}

static void part2(void) {
  char last[96], d[64];
  int st = run_child(part2_child, 3000, last, sizeof last);
  describe(st, d, sizeof d);
  printf("2. la cuenta: 3 flockfile, 2 funlockfile, el otro hilo espera; el 3º lo deja entrar: %s (%s)\n", d, last);
  CHECK(exited_ok(st), "la cuenta del lock recursivo falló en \"%s\" (%s; rc 20: el otro hilo entró con la cuenta en 1)", last, d);
}

// 3
enum { SEQS = 2000, LONE = 6000 };
static FILE *g_f;
static void *seq_writer(void *a) {
  char tag = *(char *)a;
  char line[32];
  for (int i = 0; i < SEQS; i++) {
    flockfile(g_f);
    for (int k = 1; k <= 3; k++) {
      snprintf(line, sizeof line, "%c%d-%d\n", tag, i, k);
      fputs(line, g_f);
    }
    funlockfile(g_f);
  }
  return nullptr;
}
static void *lone_writer(void *a) {
  (void)a;
  for (int i = 0; i < LONE; i++)
    fputs("Z\n", g_f);
  return nullptr;
}

static int part3_child(void) {
  char path[64];
  temp_path(path, sizeof path, "stdio-lock-3");
  g_f = fopen(path, "w+");
  unlink(path);
  if (!g_f)
    return 3;
  step("3 hilos escribiendo");
  pthread_t t[3];
  static char A = 'A', B = 'B';
  pthread_create(&t[0], nullptr, seq_writer, &A);
  pthread_create(&t[1], nullptr, seq_writer, &B);
  pthread_create(&t[2], nullptr, lone_writer, nullptr);
  for (int i = 0; i < 3; i++)
    pthread_join(t[i], nullptr);
  step("leyendo");
  fflush(g_f);
  fseek(g_f, 0, SEEK_SET);
  char line[64], prev[2][64] = {"", ""};
  long lines = 0, broken = 0, seqs = 0;
  while (fgets(line, sizeof line, g_f)) {
    lines++;
    size_t n = strlen(line);
    if (n > 3 && (line[0] == 'A' || line[0] == 'B') && strcmp(line + n - 3, "-3\n") == 0) {
      seqs++;
      char want1[64], want2[64];
      snprintf(want1, sizeof want1, "%.*s1\n", (int)(n - 2), line);
      snprintf(want2, sizeof want2, "%.*s2\n", (int)(n - 2), line);
      if (strcmp(prev[0], want1) != 0 || strcmp(prev[1], want2) != 0)
        broken++;
    }
    strcpy(prev[0], prev[1]);
    strcpy(prev[1], line);
  }
  fclose(g_f);
  printf("   (3) %ld líneas (esperaba %d), %ld secuencias, %ld mezcladas\n", lines, 2 * SEQS * 3 + LONE,
         seqs, broken);
  fflush(stdout);
  if (lines != 2L * SEQS * 3 + LONE || seqs != 2L * SEQS)
    return 30;
  if (broken != 0)
    return 31;
  step("fin");
  return 0;
}

static void part3(void) {
  char last[96], d[64];
  int st = run_child(part3_child, 20000, last, sizeof last);
  describe(st, d, sizeof d);
  printf("3. dos hilos con flockfile + 3 fputs y uno suelto: %s (%s)\n", d, last);
  CHECK(exited_ok(st), "flockfile no excluye a los otros hilos o se perdieron líneas (paso \"%s\", %s; rc 31: mezcladas)", last, d);
}

// 4
static int part4_child(void) {
  char path[64];
  temp_path(path, sizeof path, "stdio-lock-4");
  FILE *f = fopen(path, "w");
  if (!f)
    return 3;
  step("flockfile + fork");
  flockfile(f);
  fputs("padre\n", f);
  fflush(f);
  pid_t p = fork();
  if (p == 0) {
    fputs("hijo\n", f); // el hijo es el dueño: no espera
    fflush(f);
    funlockfile(f);
    flockfile(f); // y lo puede volver a tomar
    funlockfile(f);
    _exit(0);
  }
  int cst = 0;
  waitpid(p, &cst, 0);
  funlockfile(f);
  fclose(f);
  char buf[64];
  read_path(path, buf, sizeof buf);
  unlink(path);
  step("fin");
  if (!WIFEXITED(cst) || WEXITSTATUS(cst) != 0)
    return 40;
  return strcmp(buf, "padre\nhijo\n") == 0 ? 0 : 41;
}

static void part4(void) {
  char last[96], d[64];
  int st = run_child(part4_child, 8000, last, sizeof last);
  describe(st, d, sizeof d);
  printf("4. fork con el FILE tomado: el hijo sigue siendo el dueño: %s (%s)\n", d, last);
  CHECK(exited_ok(st), "fork con el FILE tomado: %s (rc 40: el hijo se colgó o falló; 41: contenido)", d);
}

// medir: `stdio_lock medir [llamadas] [hilos]`. Sin más argumentos, 4 000 000 de fputs en 1 hilo y después en 4
// sobre el mismo FILE, con el tiempo por llamada. Con los dos, sólo esa corrida (para perf stat, restando la
// de 0 llamadas).
static long calls_per_thread;
static void *spam(void *a) {
  (void)a;
  for (long i = 0; i < calls_per_thread; i++)
    fputs("x", g_f);
  return nullptr;
}
static double run_threads(long calls, int nt) {
  calls_per_thread = calls / nt;
  long long t0 = now_ns();
  if (nt == 1) {
    spam(nullptr);
  } else {
    pthread_t t[16];
    for (int i = 0; i < nt; i++)
      pthread_create(&t[i], nullptr, spam, nullptr);
    for (int i = 0; i < nt; i++)
      pthread_join(t[i], nullptr);
  }
  return calls ? (double)(now_ns() - t0) / (double)calls : 0;
}
static int medir(int argc, char **argv) {
  g_f = fopen("/dev/null", "w");
  if (argc >= 4) {
    long calls = atol(argv[2]);
    int nt = atoi(argv[3]);
    if (nt < 1 || nt > 16)
      return 2;
    run_threads(calls, nt);
    return 0;
  }
  enum { CALLS = 4'000'000 };
  run_threads(CALLS / 4, 1); // calentar
  double one = run_threads(CALLS, 1);
  double four = run_threads(CALLS, 4);
  printf("fputs a /dev/null: 1 hilo %.2f ns/llamada; 4 hilos sobre el mismo FILE %.2f ns/llamada\n", one, four);
  return 0;
}

int main(int argc, char **argv) {
  if (argc > 1 && strcmp(argv[1], "medir") == 0)
    return medir(argc, argv);
  part1();
  part2();
  part3();
  part4();
  if (failures) {
    printf("stdio_lock: %d fallas\n", failures);
    return 1;
  }
  printf("stdio_lock: OK\n");
  return 0;
}
