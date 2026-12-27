// posix_spawn. Reemplaza a la de LLVM libc 22.1.8, que ignora los atributos, copia todo el espacio de memoria (fork) y
// devuelve 0 aunque el programa no exista: el que llama se entera recién al esperar un hijo que salió con 127.
//
// El hijo comparte la memoria del padre hasta el execve (CLONE_VM | CLONE_VFORK): no copia nada, y deja su error en una
// variable que el padre lee al despertar. A cambio, en el hijo no puede correr nada que toque el estado del proceso:
// - sólo syscalls crudas, sin errno ni malloc (el TLS también es el del padre);
// - con todas las señales bloqueadas, y los manejadores vuelven a su valor por omisión antes de desbloquearlas: un
//   manejador del padre correría en el hijo, sobre la memoria de los dos.
// No corre los handlers de pthread_atfork (POSIX lo permite).

#include <errno.h>
#include <fcntl.h>
#include <linux/sched.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>

#include "arch/x86_64/syscall.h"
#include "internal/kernel_abi.h"

struct action {
  struct action *next;
  enum { OPEN, CLOSE, DUP2, CHDIR } type;
  int fd, to, flags;
  mode_t mode;
  char path[];
};

struct job {
  const char *path;
  char *const *argv, *const *envp;
  const struct action *actions;
  const posix_spawnattr_t *attr;
  uint64_t old_mask;
  int err;
};

// El struct sigaction del kernel (arch/x86/include/uapi/asm/signal.h). Ese header choca con el <signal.h> de LLVM.
struct kernel_sigaction {
  uintptr_t handler;
  unsigned long flags;
  uintptr_t restorer;
  uint64_t mask;
};
enum { HANDLER_DEFAULT = 0, HANDLER_IGNORE = 1, LAST_SIGNAL = MIDLAND_KERNEL_SIGSETSIZE * 8 };

static long sys(long n, long a, long b, long c, long d) { return midland_syscall6(n, a, b, c, d, 0, 0); }

static long run_action(const struct action *a) {
  long r;
  switch (a->type) {
  case CLOSE:
    r = sys(SYS_close, a->fd, 0, 0, 0);
    return r == -EBADF ? 0 : r; // cerrar uno que no está abierto no es un error (POSIX.1-2024)
  case CHDIR:
    return sys(SYS_chdir, (long)a->path, 0, 0, 0);
  case DUP2:
    if (a->fd == a->to) // dup3 lo rechaza; lo que se pide es que el hijo lo herede (POSIX.1-2024)
      return sys(SYS_fcntl, a->fd, F_SETFD, 0, 0);
    return sys(SYS_dup3, a->fd, a->to, 0, 0);
  case OPEN:
    r = sys(SYS_openat, AT_FDCWD, (long)a->path, a->flags, a->mode);
    if (r < 0 || r == a->fd)
      return r;
    long fd = r;
    r = sys(SYS_dup3, fd, a->fd, a->flags & O_CLOEXEC, 0);
    sys(SYS_close, fd, 0, 0, 0);
    return r;
  }
  return -EINVAL;
}

static long prepare(const struct job *j) {
  int flags = j->attr != nullptr ? j->attr->__flags : 0;
  uint64_t defaults = 0, mask = j->old_mask;
  if (flags & POSIX_SPAWN_SETSIGDEF)
    memcpy(&defaults, &j->attr->__default, sizeof defaults);
  if (flags & POSIX_SPAWN_SETSIGMASK)
    memcpy(&mask, &j->attr->__mask, sizeof mask);
  for (int s = 1; s <= LAST_SIGNAL; s++) {
    struct kernel_sigaction sa = {};
    if (s == SIGKILL || s == SIGSTOP)
      continue;
    if (!(defaults >> (s - 1) & 1)) {
      sys(SYS_rt_sigaction, s, 0, (long)&sa, MIDLAND_KERNEL_SIGSETSIZE);
      if (sa.handler == HANDLER_DEFAULT || sa.handler == HANDLER_IGNORE)
        continue;
    }
    sa = (struct kernel_sigaction){.handler = HANDLER_DEFAULT};
    sys(SYS_rt_sigaction, s, (long)&sa, 0, MIDLAND_KERNEL_SIGSETSIZE);
  }
  long r;
  if ((flags & POSIX_SPAWN_SETSID) && (r = sys(SYS_setsid, 0, 0, 0, 0)) < 0)
    return r;
  if ((flags & POSIX_SPAWN_SETPGROUP) && (r = sys(SYS_setpgid, 0, j->attr->__pgroup, 0, 0)) < 0)
    return r;
  if (flags & POSIX_SPAWN_RESETIDS) {
    long gid = sys(SYS_getgid, 0, 0, 0, 0), uid = sys(SYS_getuid, 0, 0, 0, 0);
    if ((r = sys(SYS_setresgid, -1, gid, gid, 0)) < 0 || (r = sys(SYS_setresuid, -1, uid, uid, 0)) < 0)
      return r;
  }
  for (const struct action *a = j->actions; a != nullptr; a = a->next)
    if ((r = run_action(a)) < 0)
      return r;
  sys(SYS_rt_sigprocmask, SIG_SETMASK, (long)&mask, 0, MIDLAND_KERNEL_SIGSETSIZE);
  return sys(SYS_execve, (long)j->path, (long)j->argv, (long)j->envp, 0);
}

[[noreturn]] static void child(struct job *j) {
  j->err = (int)-prepare(j);
  for (;;)
    sys(SYS_exit_group, 127, 0, 0, 0);
}

// clone con la pila del hijo en `top` (alineado a 16). El padre vuelve cuando el hijo hizo execve o terminó.
static long clone_child(struct job *j, char *top) {
  void **sp = (void **)(void *)top;
  sp[-1] = (void *)child;
  sp[-2] = j;
  long r;
  __asm__ volatile("syscall\n"
                   "test %%rax, %%rax\n"
                   "jnz 1f\n"
                   "xor %%ebp, %%ebp\n"
                   "pop %%rdi\n"
                   "pop %%rax\n"
                   "call *%%rax\n"
                   "ud2\n"
                   "1:"
                   : "=a"(r)
                   : "a"(SYS_clone), "D"(CLONE_VM | CLONE_VFORK | SIGCHLD), "S"(sp - 2)
                   : "rcx", "r11", "memory");
  return r;
}

int posix_spawn(pid_t *restrict pid, const char *restrict path, const posix_spawn_file_actions_t *actions,
                const posix_spawnattr_t *restrict attr, char *const *restrict argv, char *const *restrict envp) {
  alignas(16) char stack[4096]; // el hijo no llama a nada profundo, y el padre está detenido
  struct job j = {
      .path = path,
      .argv = argv,
      .envp = envp,
      .actions = actions != nullptr ? actions->__front : nullptr,
      .attr = attr,
  };
  uint64_t all = ~UINT64_C(0);
  sys(SYS_rt_sigprocmask, SIG_SETMASK, (long)&all, (long)&j.old_mask, MIDLAND_KERNEL_SIGSETSIZE);
  long r = clone_child(&j, stack + sizeof stack);
  if (r > 0 && j.err != 0) // no llegó a ser el programa: que no quede un zombi que nadie espera
    while (sys(SYS_wait4, r, 0, 0, 0) == -EINTR)
      ;
  sys(SYS_rt_sigprocmask, SIG_SETMASK, (long)&j.old_mask, 0, MIDLAND_KERNEL_SIGSETSIZE);
  if (r < 0)
    return (int)-r;
  if (j.err == 0 && pid != nullptr)
    *pid = (pid_t)r;
  return j.err;
}

// ---- las acciones sobre archivos ----

int posix_spawn_file_actions_init(posix_spawn_file_actions_t *fa) {
  *fa = (posix_spawn_file_actions_t){};
  return 0;
}

int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t *fa) {
  for (struct action *a = fa->__front, *next; a != nullptr; a = next) {
    next = a->next;
    free(a);
  }
  *fa = (posix_spawn_file_actions_t){};
  return 0;
}

static int add(posix_spawn_file_actions_t *fa, struct action what, const char *path) {
  if (what.fd < 0 || what.to < 0)
    return EBADF;
  size_t len = strlen(path) + 1;
  int saved = errno;
  struct action *a = malloc(sizeof *a + len);
  errno = saved;
  if (a == nullptr)
    return ENOMEM;
  *a = what;
  memcpy(a->path, path, len);
  if (fa->__back != nullptr)
    ((struct action *)fa->__back)->next = a;
  else
    fa->__front = a;
  fa->__back = a;
  return 0;
}

int posix_spawn_file_actions_addclose(posix_spawn_file_actions_t *fa, int fd) {
  return add(fa, (struct action){.type = CLOSE, .fd = fd}, "");
}
int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *fa, int fd, int to) {
  return add(fa, (struct action){.type = DUP2, .fd = fd, .to = to}, "");
}
int posix_spawn_file_actions_addopen(posix_spawn_file_actions_t *restrict fa, int fd, const char *restrict path,
                                     int flags, mode_t mode) {
  return add(fa, (struct action){.type = OPEN, .fd = fd, .flags = flags, .mode = mode}, path);
}
int posix_spawn_file_actions_addchdir_np(posix_spawn_file_actions_t *restrict fa, const char *restrict path) {
  return add(fa, (struct action){.type = CHDIR}, path);
}

// ---- los atributos ----

int posix_spawnattr_init(posix_spawnattr_t *a) {
  *a = (posix_spawnattr_t){};
  return 0;
}
int posix_spawnattr_destroy(posix_spawnattr_t *) { return 0; }

int posix_spawnattr_setflags(posix_spawnattr_t *a, short flags) {
  constexpr int known = POSIX_SPAWN_RESETIDS | POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK |
                        POSIX_SPAWN_USEVFORK | POSIX_SPAWN_SETSID;
  if (flags & ~known) // los de planificación entre ellos: mejor un error que ignorarlos
    return EINVAL;
  a->__flags = flags;
  return 0;
}
int posix_spawnattr_getflags(const posix_spawnattr_t *restrict a, short *restrict flags) {
  *flags = a->__flags;
  return 0;
}
int posix_spawnattr_setpgroup(posix_spawnattr_t *a, pid_t pgroup) {
  a->__pgroup = pgroup;
  return 0;
}
int posix_spawnattr_setsigdefault(posix_spawnattr_t *restrict a, const sigset_t *restrict set) {
  a->__default = *set;
  return 0;
}
int posix_spawnattr_setsigmask(posix_spawnattr_t *restrict a, const sigset_t *restrict set) {
  a->__mask = *set;
  return 0;
}
