// <spawn.h>, entero: reemplaza al de LLVM libc 22.1.8, donde posix_spawnattr_t está vacío. Ver src/posix_spawn.c.
#pragma once

#include <__llvm-libc-common.h>
#include <signal.h>
#include <sys/types.h>

typedef struct {
  short __flags;
  pid_t __pgroup;
  sigset_t __default;
  sigset_t __mask;
} posix_spawnattr_t;

typedef struct {
  void *__front;
  void *__back;
} posix_spawn_file_actions_t;

#define POSIX_SPAWN_RESETIDS 0x01
#define POSIX_SPAWN_SETPGROUP 0x02
#define POSIX_SPAWN_SETSIGDEF 0x04
#define POSIX_SPAWN_SETSIGMASK 0x08
#define POSIX_SPAWN_SETSCHEDPARAM 0x10 // no implementado: posix_spawnattr_setflags da EINVAL
#define POSIX_SPAWN_SETSCHEDULER 0x20  // no implementado: posix_spawnattr_setflags da EINVAL
#define POSIX_SPAWN_USEVFORK 0x40      // siempre es así
#define POSIX_SPAWN_SETSID 0x80

__BEGIN_C_DECLS

// Todas devuelven el código de error (0 si anduvo) y no tocan errno.
int posix_spawn(pid_t *__restrict, const char *__restrict, const posix_spawn_file_actions_t *,
                const posix_spawnattr_t *__restrict, char *const *__restrict, char *const *__restrict) __NOEXCEPT;

int posix_spawn_file_actions_init(posix_spawn_file_actions_t *) __NOEXCEPT;
int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t *) __NOEXCEPT;
int posix_spawn_file_actions_addclose(posix_spawn_file_actions_t *, int) __NOEXCEPT;
int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *, int, int) __NOEXCEPT;
int posix_spawn_file_actions_addopen(posix_spawn_file_actions_t *__restrict, int, const char *__restrict, int,
                                     mode_t) __NOEXCEPT;
int posix_spawn_file_actions_addchdir_np(posix_spawn_file_actions_t *__restrict, const char *__restrict) __NOEXCEPT;

int posix_spawnattr_init(posix_spawnattr_t *) __NOEXCEPT;
int posix_spawnattr_destroy(posix_spawnattr_t *) __NOEXCEPT;
int posix_spawnattr_setflags(posix_spawnattr_t *, short) __NOEXCEPT;
int posix_spawnattr_getflags(const posix_spawnattr_t *__restrict, short *__restrict) __NOEXCEPT;
int posix_spawnattr_setpgroup(posix_spawnattr_t *, pid_t) __NOEXCEPT;
int posix_spawnattr_setsigdefault(posix_spawnattr_t *__restrict, const sigset_t *__restrict) __NOEXCEPT;
int posix_spawnattr_setsigmask(posix_spawnattr_t *__restrict, const sigset_t *__restrict) __NOEXCEPT;

__END_C_DECLS
