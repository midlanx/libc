// Overlay sobre el <elf.h> de LLVM libc: agrega los tipos de program header PT_GNU_*.
//
// LLVM libc 22.1.8 no los define. Son parte del ABI de ELF en Linux, no de glibc: los emite el
// linker (lld incluido) y el kernel lee PT_GNU_STACK y PT_GNU_PROPERTY al cargar un binario
// (fs/binfmt_elf.c). libunwind usa PT_GNU_EH_FRAME para encontrar las tablas de excepciones.
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <elf.h>
#pragma clang diagnostic pop

// Copia de PT_GNU_* de <linux/elf.h>, que no se puede incluir: redefine Elf64_Addr, Elf32_Dyn y el resto de los
// tipos ELF de LLVM libc (medido: "typedef redefinition with different types"). libc/tests/uapi_copias.c la
// compara con el header del kernel en un TU aparte.
#ifndef PT_GNU_EH_FRAME
#define PT_GNU_EH_FRAME 0x6474e550 // .eh_frame_hdr
#endif
#ifndef PT_GNU_STACK
#define PT_GNU_STACK 0x6474e551 // si el stack es ejecutable
#endif
#ifndef PT_GNU_RELRO
#define PT_GNU_RELRO 0x6474e552 // sólo lectura después de relocalizar
#endif
#ifndef PT_GNU_PROPERTY
#define PT_GNU_PROPERTY 0x6474e553 // .note.gnu.property (CET, BTI)
#endif
