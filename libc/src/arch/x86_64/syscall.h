// Syscall cruda de x86_64: devuelve -errno en vez de tocar errno.
//
// LLVM libc ya expone __llvm_libc_syscall, pero ésa escribe errno. Las funciones pthread_* no
// pueden: su contrato es devolver el código de error. Por eso este camino propio.
// Convención (arch/x86/entry/entry_64.S): número en rax; argumentos en rdi, rsi, rdx, r10, r8,
// r9; la instrucción pisa rcx y r11.
#pragma once

static inline long midland_syscall6(long n, long a1, long a2, long a3, long a4, long a5,
                                    long a6) {
  register long r10 __asm__("r10") = a4;
  register long r8 __asm__("r8") = a5;
  register long r9 __asm__("r9") = a6;
  long ret;
  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10), "r"(r8), "r"(r9)
                   : "rcx", "r11", "memory");
  return ret;
}
