// Overlay sobre el <errno.h> de LLVM libc: declara program_invocation_name y
// program_invocation_short_name, que glibc declara acá con _GNU_SOURCE. Están definidas en
// src/proc/progname.c. libdispatch las busca en <errno.h> (CMakeLists.txt:267).
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <errno.h>
#pragma clang diagnostic pop

// Sin _GNU_SOURCE también fuera de -std=c*: el check de CMake de libdispatch compila sin él.
#if defined(_GNU_SOURCE) || !defined(__STRICT_ANSI__)
__BEGIN_C_DECLS
extern char *program_invocation_name;
extern char *program_invocation_short_name;
__END_C_DECLS
#endif
