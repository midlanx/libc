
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

__END_C_DECLS
