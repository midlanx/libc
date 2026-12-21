// Overlay sobre el <fcntl.h> de LLVM libc: agrega F_DUPFD_CLOEXEC, F_SETPIPE_SZ y F_GETPIPE_SZ, los
// sellos de memfd y posix_fallocate.
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <fcntl.h>
#pragma clang diagnostic pop

// No se incluye <linux/fcntl.h>: redefine struct flock y F_GETLK de forma distinta a LLVM libc.
// Estos valores son los de include/uapi/linux/fcntl.h (F_LINUX_SPECIFIC_BASE = 1024); el test
// kernel_fcntl los usa de verdad contra el kernel.
#ifndef F_DUPFD_CLOEXEC
#define F_DUPFD_CLOEXEC 1030
#endif
// La capacidad de una pipe (glibc los da con _GNU_SOURCE). Los usa de verdad libc/tests/salida_swift.c.
#ifndef F_SETPIPE_SZ
#define F_SETPIPE_SZ 1031
#define F_GETPIPE_SZ 1032
#endif
#ifndef F_ADD_SEALS
#define F_ADD_SEALS 1033
#define F_GET_SEALS 1034
#define F_SEAL_SEAL 0x0001
#define F_SEAL_SHRINK 0x0002
#define F_SEAL_GROW 0x0004
#define F_SEAL_WRITE 0x0008
#define F_SEAL_FUTURE_WRITE 0x0010
#define F_SEAL_EXEC 0x0020
#endif

#define POSIX_FADV_NORMAL 0
#define POSIX_FADV_RANDOM 1
#define POSIX_FADV_SEQUENTIAL 2
#define POSIX_FADV_WILLNEED 3
#define POSIX_FADV_DONTNEED 4
#define POSIX_FADV_NOREUSE 5

__BEGIN_C_DECLS

// Devuelve el código de error (0 si anduvo) y no toca errno. Ver src/kernel/fadvise.c.
int posix_fadvise(int, off_t, off_t, int) __NOEXCEPT;

// Devuelve el código de error (0 si anduvo) y no toca errno.
int posix_fallocate(int, off_t, off_t) __NOEXCEPT;

__END_C_DECLS
