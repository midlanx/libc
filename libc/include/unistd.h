
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
// LLVM declara `int sysconf(int)` pero su implementación (y la nuestra) devuelve long: con la
// declaración de int, un caller leería sólo eax y truncaría _SC_PHYS_PAGES en máquinas grandes.
// Se renombra la declaración de LLVM a un nombre muerto y se declara la correcta abajo.
#define sysconf __llvm_libc_sysconf_int_decl
#include_next <unistd.h>
#undef sysconf
// LLVM define syscall() como macro hacia __llvm_libc_syscall (sin errno POSIX, y no se puede tomar
// su dirección). Se la quita para declarar la función real de src/kernel/syscall.c.
#undef syscall
#pragma clang diagnostic pop


// POSIX: <unistd.h> define NULL "as described in <stddef.h>". LLVM libc 22.1.8 no lo define acá;
// el _SynchronizationShims.h de Swift (Synchronization) lo usa con sólo <unistd.h> incluido.
#include <llvm-libc-macros/null-macro.h>

#ifndef __MIDLAND_USECONDS_T
#define __MIDLAND_USECONDS_T
typedef unsigned int useconds_t;
#endif

// sysconf: LLVM libc sólo conoce _SC_PAGESIZE (=1) y devuelve 0 para cualquier otro nombre.
// Los números nuevos son los de glibc/Linux para no chocar con el 1 de LLVM. La implementación
// propia (src/proc/sysconf.c) reemplaza a la de LLVM y mantiene _SC_PAGESIZE.
// POSIX: un sistema con threads define _POSIX_THREADS (> 0) en <unistd.h>. LLVM libc 22.1.8 no
// lo define, y hay código que con eso apaga los atributos de pthread (libdispatch, queue.c).
#ifndef _POSIX_THREADS
#define _POSIX_THREADS 200809L
#endif
#define _SC_CLK_TCK 2
#define _SC_OPEN_MAX 4
#define _SC_NPROCESSORS_CONF 83
#define _SC_NPROCESSORS_ONLN 84
#define _SC_PHYS_PAGES 85
#define _SC_AVPHYS_PAGES 86
#define _SC_GETPW_R_SIZE_MAX 70

__BEGIN_C_DECLS

long sysconf(int) __NOEXCEPT;
int getdtablesize(void) __NOEXCEPT; // el límite de descriptores abiertos: src/proc/misc.c
gid_t getegid(void) __NOEXCEPT;
int usleep(useconds_t) __NOEXCEPT;

// Duerme `seconds`; si una señal corta la espera devuelve los segundos que faltaron. Ver
// src/proc/sleep.c.
unsigned int sleep(unsigned int) __NOEXCEPT;

// syscall(2) genérica: hasta 6 argumentos; -1 y errno si falla. Ver src/kernel/syscall.c.
long syscall(long, ...) __NOEXCEPT;

__END_C_DECLS
