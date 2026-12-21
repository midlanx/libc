// Overlay sobre el <fcntl.h> de LLVM libc: agrega lo de Linux que le falta (F_DUPFD_CLOEXEC, F_*PIPE_SZ, los
// sellos de memfd, POSIX_FADV_*), todo del header del kernel, y posix_fadvise/posix_fallocate.
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <fcntl.h>
#pragma clang diagnostic pop

// F_DUPFD_CLOEXEC, F_SETPIPE_SZ, F_GETPIPE_SZ, F_ADD_SEALS, F_GET_SEALS y F_SEAL_* salen del header del kernel
// (la UAPI es la única fuente; nada de copias a mano), igual que LOCK_SH/LOCK_EX/LOCK_NB/LOCK_UN (que vienen de
// asm-generic/fcntl.h, incluido por éste). <linux/fcntl.h> convive con el de LLVM libc: antes se creía que
// chocaba por struct flock, pero el fcntl.h de LLVM libc 22.1.8 no la declara, y las macros comunes (O_*, F_GETLK,
// AT_*) son idénticas. Medido: un TU con <fcntl.h> y <linux/fcntl.h> en cualquier orden compila sin avisos en
// C23 y en C++23 (libc/tests/uapi_includes.c y .cpp lo siguen midiendo).
#include <linux/fcntl.h>
// POSIX_FADV_*: linux/fadvise.h (con los valores por arquitectura: en x86_64 DONTNEED=4 y NOREUSE=5).
#include <linux/fadvise.h>

__BEGIN_C_DECLS

// Devuelve el código de error (0 si anduvo) y no toca errno. Ver src/kernel/fadvise.c.
int posix_fadvise(int, off_t, off_t, int) __NOEXCEPT;

// Devuelve el código de error (0 si anduvo) y no toca errno.
int posix_fallocate(int, off_t, off_t) __NOEXCEPT;

__END_C_DECLS
