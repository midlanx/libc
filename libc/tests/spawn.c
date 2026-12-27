// posix_spawn con sus acciones y atributos. El hijo es este mismo programa (argv[1] dice qué mirar) o /bin/sh.

#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <threads.h>
#include <unistd.h>

#include "check.h"

extern char **environ;

// El hijo: escribe en la salida lo que ve.
static int child(const char *what) {
  sigset_t set;
  if (strcmp(what, "cwd") == 0) {
    char buf[512];
    printf("%s", getcwd(buf, sizeof buf));
  } else if (strcmp(what, "pgrp") == 0) {
    printf("%d", syscall(SYS_getpgid, 0, 0, 0, 0, 0, 0) == getpid());
  } else if (strcmp(what, "sid") == 0) {
    printf("%d", getsid(0) == getpid());
  } else if (strcmp(what, "mask") == 0) {
    sigprocmask(SIG_BLOCK, nullptr, &set);
    printf("%d%d", sigismember(&set, SIGUSR1), sigismember(&set, SIGUSR2));
  } else if (strcmp(what, "signals") == 0) {
    struct sigaction a, b, c;
    sigaction(SIGUSR1, nullptr, &a);
    sigaction(SIGUSR2, nullptr, &b);
    sigaction(SIGPIPE, nullptr, &c);
    printf("%d%d%d", a.sa_handler == SIG_DFL, b.sa_handler == SIG_DFL, c.sa_handler == SIG_IGN);
  } else if (strcmp(what, "fds") == 0) {
    printf("%d%d", fcntl(7, F_GETFD) >= 0, fcntl(8, F_GETFD) >= 0);
  } else if (strcmp(what, "env") == 0) {
    printf("%s", getenv("SOLO"));
  }
  return 0;
}

static const char *self;

// Corre el hijo con la salida en un pipe y deja lo que escribió en `out`. Devuelve lo que dio posix_spawn.
static int run(const char *what, posix_spawn_file_actions_t *fa, const posix_spawnattr_t *attr, char *const *env,
               char out[static 512]) {
  int fds[2], status = -1;
  posix_spawn_file_actions_t own;
  posix_spawn_file_actions_init(&own);
  if (fa == nullptr)
    fa = &own;
  CHECK(pipe2(fds, O_CLOEXEC) == 0);
  CHECK(posix_spawn_file_actions_adddup2(fa, fds[1], STDOUT_FILENO) == 0);
  pid_t pid;
  int err = posix_spawn(&pid, self, fa, attr, (char *[]){(char *)"spawn", (char *)what, nullptr}, env);
  close(fds[1]);
  size_t n = 0;
  for (ssize_t r; (r = read(fds[0], out + n, 511 - n)) > 0;)
    n += (size_t)r;
  out[n] = '\0';
  close(fds[0]);
  if (err == 0)
    CHECK(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
  posix_spawn_file_actions_destroy(fa);
  return err;
}

static void handler(int) {}

static int many(void *) {
  int bad = 0;
  for (int i = 0; i < 50; i++) {
    pid_t pid;
    int status;
    if (posix_spawn(&pid, "/bin/sh", nullptr, nullptr, (char *[]){(char *)"sh", (char *)"-c", (char *)"exit 3", nullptr},
                    environ) != 0 ||
        waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status) != 3)
      bad++;
  }
  return bad;
}

int main(int argc, char **argv) {
  if (argc > 1)
    return child(argv[1]);
  char path[1024], out[512];
  self = realpath("/proc/self/exe", path);
  posix_spawnattr_t attr;
  posix_spawn_file_actions_t fa;
  sigset_t set;

  // El error de execve llega a quien llama, y no queda un hijo sin esperar.
  pid_t pid = -7;
  CHECK(posix_spawn(&pid, "/no/existe", nullptr, nullptr, (char *[]){nullptr}, environ) == ENOENT && pid == -7);
  CHECK(posix_spawn(&pid, "/etc/passwd", nullptr, nullptr, (char *[]){nullptr}, environ) == EACCES);
  CHECK(waitpid(-1, nullptr, WNOHANG) == -1 && errno == ECHILD);

  CHECK(run("env", nullptr, nullptr, (char *[]){(char *)"SOLO=este", nullptr}, out) == 0 && strcmp(out, "este") == 0);

  // chdir: cambia el directorio del hijo y no el de este proceso; las acciones van en orden.
  char before[512], after[512];
  CHECK(getcwd(before, sizeof before) != nullptr);
  posix_spawn_file_actions_init(&fa);
  CHECK(posix_spawn_file_actions_addchdir_np(&fa, "/usr") == 0 && posix_spawn_file_actions_addchdir_np(&fa, "..") == 0);
  CHECK(posix_spawn_file_actions_addchdir_np(&fa, "etc") == 0);
  CHECK(run("cwd", &fa, nullptr, environ, out) == 0 && strcmp(out, "/etc") == 0);
  CHECK(getcwd(after, sizeof after) != nullptr && strcmp(before, after) == 0);
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addchdir_np(&fa, "/no/existe");
  CHECK(run("cwd", &fa, nullptr, environ, out) == ENOENT);

  // Descriptores: abrir en un número, cerrar uno que no está, y dup2 sobre sí mismo saca O_CLOEXEC.
  int fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
  CHECK(dup3(fd, 8, O_CLOEXEC) == 8);
  CHECK(run("fds", nullptr, nullptr, environ, out) == 0 && strcmp(out, "00") == 0);
  posix_spawn_file_actions_init(&fa);
  CHECK(posix_spawn_file_actions_addopen(&fa, 7, "/dev/null", O_RDONLY, 0) == 0);
  CHECK(posix_spawn_file_actions_addclose(&fa, 200) == 0 && posix_spawn_file_actions_adddup2(&fa, 8, 8) == 0);
  CHECK(run("fds", &fa, nullptr, environ, out) == 0 && strcmp(out, "11") == 0);
  posix_spawn_file_actions_init(&fa);
  CHECK(posix_spawn_file_actions_addclose(&fa, -1) == EBADF && posix_spawn_file_actions_adddup2(&fa, 1, -1) == EBADF);
  posix_spawn_file_actions_addopen(&fa, 7, "/no/existe", O_RDONLY, 0);
  CHECK(run("fds", &fa, nullptr, environ, out) == ENOENT);
  close(fd);
  close(8);

  // Atributos.
  short flags = 1;
  CHECK(posix_spawnattr_init(&attr) == 0 && posix_spawnattr_getflags(&attr, &flags) == 0 && flags == 0);
  CHECK(run("pgrp", nullptr, &attr, environ, out) == 0 && strcmp(out, "0") == 0);
  CHECK(posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP) == 0 && posix_spawnattr_setpgroup(&attr, 0) == 0);
  CHECK(run("pgrp", nullptr, &attr, environ, out) == 0 && strcmp(out, "1") == 0);
  CHECK(posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID) == 0);
  CHECK(run("sid", nullptr, &attr, environ, out) == 0 && strcmp(out, "1") == 0);
  CHECK(posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSCHEDULER) == EINVAL); // no se ignora

  // Señales: por omisión se hereda la máscara; un manejador vuelve a su valor por omisión, y lo ignorado sigue ignorado.
  sigemptyset(&set);
  sigaddset(&set, SIGUSR1);
  sigprocmask(SIG_BLOCK, &set, nullptr);
  CHECK(posix_spawnattr_setflags(&attr, 0) == 0);
  CHECK(run("mask", nullptr, &attr, environ, out) == 0 && strcmp(out, "10") == 0);
  sigemptyset(&set);
  sigaddset(&set, SIGUSR2);
  CHECK(posix_spawnattr_setsigmask(&attr, &set) == 0 && posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGMASK) == 0);
  CHECK(run("mask", nullptr, &attr, environ, out) == 0 && strcmp(out, "01") == 0);
  sigprocmask(SIG_BLOCK, nullptr, &set);
  CHECK(sigismember(&set, SIGUSR1) == 1 && sigismember(&set, SIGUSR2) == 0); // la de este proceso no cambió
  sigemptyset(&set);
  sigprocmask(SIG_SETMASK, &set, nullptr);
  sigaction(SIGUSR1, &(struct sigaction){.sa_handler = handler}, nullptr);
  sigaction(SIGUSR2, &(struct sigaction){.sa_handler = SIG_IGN}, nullptr);
  sigaction(SIGPIPE, &(struct sigaction){.sa_handler = SIG_IGN}, nullptr);
  CHECK(run("signals", nullptr, nullptr, environ, out) == 0 && strcmp(out, "101") == 0);
  sigaddset(&set, SIGUSR2);
  CHECK(posix_spawnattr_setsigdefault(&attr, &set) == 0 && posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGDEF) == 0);
  CHECK(run("signals", nullptr, &attr, environ, out) == 0 && strcmp(out, "111") == 0);
  struct sigaction sa;
  sigaction(SIGUSR1, nullptr, &sa);
  CHECK(sa.sa_handler == handler); // el hijo comparte la memoria, no los manejadores
  CHECK(posix_spawnattr_destroy(&attr) == 0);

  // Varios hilos a la vez, y popen/system, que van por acá.
  thrd_t th[4];
  for (int i = 0; i < 4; i++)
    CHECK(thrd_create(&th[i], many, nullptr) == thrd_success);
  for (int i = 0; i < 4; i++) {
    int bad = -1;
    CHECK(thrd_join(th[i], &bad) == thrd_success && bad == 0);
  }
  CHECK(WEXITSTATUS(system("exit 5")) == 5);
  FINISH("spawn");
}
