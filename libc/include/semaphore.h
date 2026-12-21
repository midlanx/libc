// <semaphore.h>: LLVM libc 22.1.8 no trae semáforos POSIX. Implementación sobre futex en
// src/kernel/semaphore.c.
//
// Sólo semáforos SIN NOMBRE (sem_init). sem_open, sem_close y sem_unlink (los con nombre, que
// viven en /dev/shm) NO están declarados ni implementados: nadie en la pila los usa y un stub
// que devolviera error sin avisar rompería la regla 5.
//
// Layout de sem_t (32 bytes, alineado a 4, igual que el de glibc en x86_64 para que un binario
// que lo embeba en memoria compartida vea el mismo tamaño):
//   unsigned __value     @0   el contador; también es la palabra del futex.
//   unsigned __nwaiters  @4   threads dormidos o por dormir; si es 0, sem_post se ahorra el wake.
//   int      __pshared   @8   distinto de 0: futex no privado, usable entre procesos.
//   char     __pad[20]   @12  reservado.
#pragma once

#include <limits.h>
#include <time.h>

#ifndef __BEGIN_C_DECLS
#include <__llvm-libc-common.h>
#endif

typedef struct {
  unsigned int __value;
  unsigned int __nwaiters;
  int __pshared;
  char __pad[20];
} sem_t;

#define SEM_VALUE_MAX INT_MAX
#define SEM_FAILED ((sem_t *)0)

__BEGIN_C_DECLS

// Todas devuelven 0 o -1 con errno.
int sem_init(sem_t *, int pshared, unsigned int value) __NOEXCEPT;
int sem_destroy(sem_t *) __NOEXCEPT;
// Si una señal interrumpe la espera, vuelve -1/EINTR (POSIX lo permite): el que llama decide si
// reintenta. No se reintenta adentro porque entonces un handler nunca podría cortar la espera.
int sem_wait(sem_t *) __NOEXCEPT;
int sem_trywait(sem_t *) __NOEXCEPT;
// abstime contra CLOCK_REALTIME. EINVAL si tv_nsec está fuera de rango, ETIMEDOUT si vence.
int sem_timedwait(sem_t *__restrict, const struct timespec *__restrict) __NOEXCEPT;
int sem_post(sem_t *) __NOEXCEPT;  // EOVERFLOW si el valor ya es SEM_VALUE_MAX
int sem_getvalue(sem_t *__restrict, int *__restrict) __NOEXCEPT;

__END_C_DECLS
