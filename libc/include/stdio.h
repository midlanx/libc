
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <stdio.h>
#pragma clang diagnostic pop

#include "llvm-libc-types/size_t.h"
#include "llvm-libc-types/ssize_t.h"

#include <stdarg.h>

__BEGIN_C_DECLS

// printf sobre un fd, sin FILE. Devuelven los bytes escritos o -1. Ver src/proc/dprintf.c.
int dprintf(int, const char *__restrict, ...) __NOEXCEPT;
int vdprintf(int, const char *__restrict, va_list) __NOEXCEPT;

ssize_t getdelim(char **__restrict, size_t *__restrict, int, FILE *__restrict) __NOEXCEPT;
ssize_t getline(char **__restrict, size_t *__restrict, FILE *__restrict) __NOEXCEPT;

// Sobre fopencookie de LLVM libc. Ver src/memstream.c.
FILE *open_memstream(char **, size_t *) __NOEXCEPT;

// LLVM libc 22.1.8 no trae rewind. Ver src/fs.c.
void rewind(FILE *) __NOEXCEPT;

int renameat(int, const char *, int, const char *) __NOEXCEPT; // src/fs.c

// Corren /bin/sh -c vía posix_spawn: dependen del shell del sistema. Ver src/spawn.c.
FILE *popen(const char *, const char *);
int pclose(FILE *);

__END_C_DECLS
