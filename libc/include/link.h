// Overlay sobre el <link.h> de LLVM libc: agrega dl_iterate_phdr.
//
// LLVM libc 22.1.8 define struct dl_phdr_info pero no la función. libunwind la usa para
// encontrar las tablas de unwind, y radv para leer el build-id del driver (cache de shaders).
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <link.h>
#pragma clang diagnostic pop

#include "llvm-libc-types/__dl_iterate_phdr_callback_t.h"

__BEGIN_C_DECLS

int dl_iterate_phdr(__dl_iterate_phdr_callback_t, void *);

__END_C_DECLS
