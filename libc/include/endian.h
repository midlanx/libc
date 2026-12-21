// Overlay sobre el <endian.h> de LLVM libc: agrega los nombres con doble guion bajo de glibc
// (__LITTLE_ENDIAN, __BIG_ENDIAN, __PDP_ENDIAN, __BYTE_ORDER) y PDP_ENDIAN. LLVM libc 22.1.8 sólo
// define LITTLE_ENDIAN, BIG_ENDIAN y BYTE_ORDER. Los pide libdispatch (src/transform.c).
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <endian.h>
#pragma clang diagnostic pop

#ifndef __LITTLE_ENDIAN
#define __LITTLE_ENDIAN 1234
#endif
#ifndef __BIG_ENDIAN
#define __BIG_ENDIAN 4321
#endif
#ifndef __PDP_ENDIAN
#define __PDP_ENDIAN 3412
#endif
#ifndef PDP_ENDIAN
#define PDP_ENDIAN __PDP_ENDIAN
#endif
#ifndef __BYTE_ORDER
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
#define __BYTE_ORDER __LITTLE_ENDIAN
#else
#define __BYTE_ORDER __BIG_ENDIAN
#endif
#endif
