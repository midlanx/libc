// Lo del ABI del kernel que la parte C no puede tomar de un header UAPI porque choca con el de LLVM libc.
// Cada ítem tiene su porqué y su test: libc/tests/uapi_copias.c lo compara con el header del kernel.
#pragma once

// Tamaño del sigset del kernel, el último argumento de rt_sigprocmask, rt_sigsuspend y signalfd4: el sizeof(sigset_t)
// de asm/signal.h en x86_64 (64 señales, 8 bytes). No se puede incluir <asm/signal.h> junto a <signal.h> de LLVM libc
// (medido: "typedef redefinition with different types", sigset_t).
#define MIDLAND_KERNEL_SIGSETSIZE 8
