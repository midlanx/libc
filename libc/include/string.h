// Overlay sobre el <string.h> de LLVM libc: trae también <strings.h>.
//
// POSIX declara strcasecmp/strncasecmp en <strings.h>, pero glibc los expone también desde
// <string.h> y hay código que depende de eso (Mesa, por ejemplo). Se replica ese comportamiento
// en vez de parchear a cada usuario.
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <string.h>
#pragma clang diagnostic pop

#include <strings.h>
