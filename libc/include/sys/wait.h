// Overlay sobre el <sys/wait.h> de LLVM libc: corrige WIFSIGNALED y WIFSTOPPED.
//
// En LLVM libc 22.1.8, WIFSIGNALED es ((s & 0x7f) + 1) >= 2
// (llvm-libc-macros/linux/sys-wait-macros.h:18), y con un proceso parado (los 7 bits bajos en
// 0x7f) da verdadero. El contrato POSIX dice que es verdadero sólo si el proceso terminó por una
// señal. Lo midió Plataforma con PTRACE_EVENT_STOP (estado 0x80057f).
//
// La forma nueva evalúa el argumento una sola vez, como la de LLVM: los 7 bits bajos más uno, de
// nuevo en 7 bits, dan 0 para 0x7f (parado), 1 para 0 (terminó con exit) y 2..0x7f para una señal.
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <sys/wait.h>
#pragma clang diagnostic pop

#undef WIFSIGNALED
#define WIFSIGNALED(status) (((((status) & 0x7f) + 1) & 0x7f) >= 2)

// WIFSTOPPED en LLVM es (s & 0x7f) == 0x7f: con un proceso continuado (0xffff, WIFCONTINUED) da
// verdadero. Parado es el byte bajo entero en 0x7f, con la señal en los bits 8-15; continuado es
// 0xffff. Lo encontró el test wait_macros.
#undef WIFSTOPPED
#define WIFSTOPPED(status) (((status) & 0xff) == 0x7f)
