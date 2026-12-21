
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <sys/time.h>
#pragma clang diagnostic pop

__BEGIN_C_DECLS

// gettimeofday ya está en libc.a de LLVM; faltaba la declaración. El segundo parámetro es la
// zona horaria, obsoleta: se pasa nullptr.
int gettimeofday(struct timeval *__restrict, void *__restrict) __NOEXCEPT;

__END_C_DECLS
