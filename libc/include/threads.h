// Overlay sobre el <threads.h> de LLVM libc (C11).
//
// LLVM libc 22.1.8 declara mal mtx_destroy (`int mtx_destroy(void)`) y no tiene mtx_trylock,
// mtx_timedlock, cnd_timedwait, thrd_sleep ni thrd_yield. Los mtx_* y cnd_* de MidlandUI son los de libc/src, sobre los
// mismos mutex y variables de condición que pthread_*.
#pragma once

#include <time.h>

// La declaración rota queda bajo otro nombre y se declara la correcta.
#define mtx_destroy __midland_llvm_libc_mtx_destroy_mal_declarado
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <threads.h>
#pragma clang diagnostic pop
#undef mtx_destroy

// En C11/C17, <threads.h> define thread_local (en C23 y C++ es palabra clave). LLVM libc no lo
// hace, y Mesa compila con C11.
#if !defined(__cplusplus) && (!defined(__STDC_VERSION__) || __STDC_VERSION__ < 202311L)
#define thread_local _Thread_local
#endif

__BEGIN_C_DECLS

int thrd_sleep(const struct timespec *, struct timespec *) __NOEXCEPT;
void thrd_yield(void) __NOEXCEPT;

void mtx_destroy(mtx_t *) __NOEXCEPT;
int mtx_trylock(mtx_t *) __NOEXCEPT;
int mtx_timedlock(mtx_t *__restrict, const struct timespec *__restrict) __NOEXCEPT;
int cnd_timedwait(cnd_t *__restrict, mtx_t *__restrict, const struct timespec *__restrict);

__END_C_DECLS
