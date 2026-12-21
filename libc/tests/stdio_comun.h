// Lo común de las pruebas del stdio (stdio_lock, stdio_exit, stdio_fflush_null): correr una parte en un
// proceso hijo con plazo, para que un cuelgue sea una FALLA con nombre y no deje la suite trabada.
#pragma once

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int failures;

#define CHECK(cond, ...)                                                                           \
  do {                                                                                             \
    if (!(cond)) {                                                                                 \
      printf("FALLA %s:%d: ", __FILE__, __LINE__);                                                 \
      printf(__VA_ARGS__);                                                                         \
      printf("\n");                                                                                \
      failures++;                                                                                  \
    }                                                                                              \
  } while (0)

static long long now_ns(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1'000'000'000LL + t.tv_nsec;
}

// El hijo avisa por esta pipe en qué paso está: si se cuelga, el padre sabe dónde.
static int step_fd = -1;
[[maybe_unused]] static void step(const char *name) {
  if (step_fd >= 0) {
    char line[96];
    int n = snprintf(line, sizeof line, "%s\n", name);
    (void)!write(step_fd, line, (size_t)n);
  }
}

enum { CHILD_TIMEOUT = -1 };

// Corre fn en un proceso hijo con un plazo de ms milisegundos. Devuelve el status de waitpid, o
// CHILD_TIMEOUT si se colgó (y lo mata); en last_step queda el último paso que anunció el hijo.
static int run_child(int (*fn)(void), int ms, char *last_step, size_t last_len) {
  int p[2];
  if (pipe(p) != 0)
    return -2;
  fflush(stdout);
  pid_t pid = fork();
  if (pid == 0) {
    close(p[0]);
    step_fd = p[1];
    _exit(fn());
  }
  close(p[1]);
  fcntl(p[0], F_SETFL, O_NONBLOCK);
  char acc[4096];
  size_t used = 0;
  long long end = now_ns() + ms * 1'000'000LL;
  int st = 0;
  bool done = false;
  for (;;) {
    ssize_t r = read(p[0], acc + used, sizeof acc - 1 - used);
    if (r > 0)
      used += (size_t)r;
    if (used > sizeof acc / 2) { // se queda con el final
      memmove(acc, acc + used - 256, 256);
      used = 256;
    }
    if (waitpid(pid, &st, WNOHANG) == pid) {
      done = true;
      break;
    }
    if (now_ns() > end)
      break;
    struct timespec d = {0, 5'000'000};
    nanosleep(&d, nullptr);
  }
  ssize_t r;
  while ((r = read(p[0], acc + used, sizeof acc - 1 - used)) > 0)
    used += (size_t)r;
  close(p[0]);
  acc[used] = 0;
  if (last_step && last_len) {
    // la última línea completa
    char *end_nl = used ? acc + used - 1 : acc;
    if (used && *end_nl == '\n')
      *end_nl = 0;
    char *last = strrchr(acc, '\n');
    snprintf(last_step, last_len, "%s", last ? last + 1 : acc);
  }
  if (!done) {
    kill(pid, SIGKILL);
    waitpid(pid, &st, 0);
    return CHILD_TIMEOUT;
  }
  return st;
}

static bool exited_ok(int st) { return st != CHILD_TIMEOUT && WIFEXITED(st) && WEXITSTATUS(st) == 0; }

static void describe(int st, char *out, size_t n) {
  if (st == CHILD_TIMEOUT)
    snprintf(out, n, "colgado (plazo vencido)");
  else if (WIFSIGNALED(st))
    snprintf(out, n, "señal %d", WTERMSIG(st));
  else
    snprintf(out, n, "rc %d", WEXITSTATUS(st));
}

// El contenido de un archivo por su ruta, con read(2): no pasa por el stdio que se prueba.
static ssize_t read_path(const char *path, char *buf, size_t n) {
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0)
    return -1;
  ssize_t total = 0, r;
  while (total < (ssize_t)n - 1 && (r = read(fd, buf + total, n - 1 - (size_t)total)) > 0)
    total += r;
  close(fd);
  buf[total] = 0;
  return total;
}

// Un archivo nuevo y vacío en /tmp. Sin mkstemp: stdio_exit_llvm se enlaza con LLVM libc sola, que no la
// tiene (la pone la isla).
static void temp_path(char *path, size_t n, const char *tag) {
  static int seq;
  for (;;) {
    snprintf(path, n, "/tmp/midland-%s-%d-%d", tag, (int)getpid(), __atomic_add_fetch(&seq, 1, __ATOMIC_RELAXED));
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd >= 0) {
      close(fd);
      return;
    }
  }
}
