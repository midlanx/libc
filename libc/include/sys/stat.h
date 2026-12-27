
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <sys/stat.h>
#pragma clang diagnostic pop

// Nombres POSIX clásicos de los tiempos de struct stat, como hace glibc. LLVM libc sólo trae
// st_atim/st_mtim/st_ctim (struct timespec).
#define st_atime st_atim.tv_sec
#define st_mtime st_mtim.tv_sec
#define st_ctime st_ctim.tv_sec

__BEGIN_C_DECLS

// Ver src/fs.c.
int mknod(const char *, mode_t, dev_t) __NOEXCEPT;
int mknodat(int, const char *, mode_t, dev_t) __NOEXCEPT;
int mkfifo(const char *, mode_t) __NOEXCEPT;
int mkfifoat(int, const char *, mode_t) __NOEXCEPT;

__END_C_DECLS

__BEGIN_C_DECLS

// LLVM libc 22.1.8 trae fstat/stat/lstat pero no fstatat. Ver src/fs.c.
int fstatat(int, const char *__restrict, struct stat *__restrict, int) __NOEXCEPT;

// Los tiempos de acceso y de modificación, en ese orden; nullptr = ahora. Ver src/fs.c. UTIME_* van en tv_nsec; son de
// include/linux/stat.h, que no se instala: los verifica libc/tests/uapi_fuente.c.
#define UTIME_NOW ((1L << 30) - 1L)
#define UTIME_OMIT ((1L << 30) - 2L)
int futimens(int, const struct timespec[2]) __NOEXCEPT;
int utimensat(int, const char *, const struct timespec[2], int) __NOEXCEPT;

__END_C_DECLS
