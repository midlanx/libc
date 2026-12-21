// Overlay sobre el <dirent.h> de LLVM libc: los DT_* y el resto de la API de directorios.
//
// La implementación de directorios es propia (src/dirent.c) y reemplaza a la de LLVM libc
// 22.1.8, que no tiene rewinddir ni fdopendir y guarda su estado en una clase C++ privada. Se
// usa el mismo struct dirent de LLVM, que coincide con el linux_dirent64 del kernel.
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <dirent.h>
#pragma clang diagnostic pop

// Tipos de entrada (d_type), los de include/linux/fs_dirent.h del kernel
// (el d_type de getdents64; ABI, no cambian). libc/tests/uapi_fuente.c los compara con ese archivo.
#define DT_UNKNOWN 0
#define DT_FIFO 1
#define DT_CHR 2
#define DT_DIR 4
#define DT_BLK 6
#define DT_REG 8
#define DT_LNK 10
#define DT_SOCK 12

__BEGIN_C_DECLS

DIR *fdopendir(int) __NOEXCEPT;
void rewinddir(DIR *) __NOEXCEPT;

__END_C_DECLS
