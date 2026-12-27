// popen, pclose y system sobre posix_spawn (posix_spawn.c).
//
// Los tres corren "/bin/sh -c <comando>", como pide POSIX: dependen del shell que tenga el
// sistema. En MidlandUI los usa sólo código de debug de Mesa (desensambladores externos).
//
// Límite: system() no ignora SIGINT/SIGQUIT ni bloquea SIGCHLD mientras espera, como pide
// POSIX. Ninguno de los usos actuales depende de eso.

#include <errno.h>
#include <fcntl.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <threads.h>
#include <unistd.h>

extern char **environ;

static int spawn_shell(pid_t *pid, const char *cmd, posix_spawn_file_actions_t *actions) {
  char *argv[] = {(char *)"sh", (char *)"-c", (char *)cmd, nullptr};
  return posix_spawn(pid, "/bin/sh", actions, nullptr, argv, environ);
}

static int wait_child(pid_t pid) {
  int status;
  pid_t r;
  do {
    r = waitpid(pid, &status, 0);
  } while (r < 0 && errno == EINTR);
  return r < 0 ? -1 : status;
}

// popen necesita recordar qué proceso corresponde a cada FILE para que pclose lo espere.
struct child {
  FILE *f;
  pid_t pid;
  struct child *next;
};
static struct child *children;
static mtx_t children_lock;  // mtx_t cero = mutex libre (ver src/pthread_mutex.c)

FILE *popen(const char *cmd, const char *mode) {
  bool reading = mode[0] == 'r';
  if ((mode[0] != 'r' && mode[0] != 'w') || (mode[1] != '\0' && mode[1] != 'e')) {
    errno = EINVAL;
    return nullptr;
  }
  int fds[2];
  if (pipe2(fds, O_CLOEXEC) < 0)
    return nullptr;
  int parent_end = reading ? fds[0] : fds[1];
  int child_end = reading ? fds[1] : fds[0];

  // dup2 en el hijo limpia O_CLOEXEC del extremo que hereda; el resto se cierra al exec.
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_adddup2(&actions, child_end, reading ? STDOUT_FILENO : STDIN_FILENO);
  pid_t pid;
  int err = spawn_shell(&pid, cmd, &actions);
  posix_spawn_file_actions_destroy(&actions);
  close(child_end);
  if (err != 0) {
    close(parent_end);
    errno = err;
    return nullptr;
  }

  struct child *c = malloc(sizeof *c);
  FILE *f = c == nullptr ? nullptr : fdopen(parent_end, reading ? "r" : "w");
  if (f == nullptr) {
    free(c);
    close(parent_end);
    wait_child(pid);
    return nullptr;
  }
  *c = (struct child){.f = f, .pid = pid};
  mtx_lock(&children_lock);
  c->next = children;
  children = c;
  mtx_unlock(&children_lock);
  return f;
}

int pclose(FILE *f) {
  mtx_lock(&children_lock);
  struct child **link = &children;
  while (*link != nullptr && (*link)->f != f)
    link = &(*link)->next;
  struct child *c = *link;
  if (c != nullptr)
    *link = c->next;
  mtx_unlock(&children_lock);
  if (c == nullptr) {
    errno = ECHILD;
    return -1;
  }
  pid_t pid = c->pid;
  free(c);
  fclose(f);
  return wait_child(pid);
}

int system(const char *cmd) {
  if (cmd == nullptr)
    return access("/bin/sh", X_OK) == 0;
  pid_t pid;
  int err = spawn_shell(&pid, cmd, nullptr);
  if (err != 0) {
    errno = err;
    return -1;
  }
  return wait_child(pid);
}
