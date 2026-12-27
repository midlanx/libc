
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <stdlib.h>
#pragma clang diagnostic pop

#include "llvm-libc-types/size_t.h"

#include <alloca.h>

__BEGIN_C_DECLS

// posix_memalign la define libc/rt (memoria.rs); LLVM libc no la declara. Sin __NOEXCEPT a
// propósito: el <mm_malloc.h> de clang la redeclara sin especificación de excepciones en C++, y
// dos declaraciones distintas no compilan.
int posix_memalign(void **, size_t, size_t);

int setenv(const char *, const char *, int) __NOEXCEPT;
int unsetenv(const char *) __NOEXCEPT;

// Resuelve vía /proc/self/fd: requiere /proc montado (ver src/proc/realpath.c).
char *realpath(const char *__restrict, char *__restrict) __NOEXCEPT;

int mkstemp(char *) __NOEXCEPT;
int mkostemp(char *, int) __NOEXCEPT;
int mkstemps(char *, int) __NOEXCEPT;
int mkostemps(char *, int, int) __NOEXCEPT;
// Sólo elige un nombre: entre esto y crearlo, otro proceso puede tomarlo. Para un archivo, mkstemp. Si falla, deja la
// plantilla en "".
char *mktemp(char *) __NOEXCEPT;

// getenv, salvo en un programa con más privilegios que quien lo corre (setuid, setgid): ahí, nullptr.
char *secure_getenv(const char *) __NOEXCEPT;

long random(void) __NOEXCEPT;
void srandom(unsigned int) __NOEXCEPT;

// Corre /bin/sh -c: depende del shell del sistema. Ver src/spawn.c.
int system(const char *);

__END_C_DECLS
