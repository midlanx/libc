#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <malloc.h>
#pragma clang diagnostic pop

__BEGIN_C_DECLS

// Lo que se puede usar del bloque: el tamaño de su clase, no el que se pidió (libc/rt/src/memoria.rs).
size_t malloc_usable_size(const void *) __NOEXCEPT;

__END_C_DECLS
