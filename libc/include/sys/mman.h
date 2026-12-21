// Overlay sobre el <sys/mman.h> de LLVM libc: agrega memfd_create y las constantes MFD_*.
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <sys/mman.h>
#pragma clang diagnostic pop

#include <linux/memfd.h>

__BEGIN_C_DECLS

int memfd_create(const char *, unsigned int) __NOEXCEPT;

__END_C_DECLS
