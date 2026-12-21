// Overlay sobre el <endian.h> de LLVM libc: agrega los nombres con doble guion bajo de glibc
// (__LITTLE_ENDIAN, __BIG_ENDIAN, __PDP_ENDIAN, __BYTE_ORDER) y PDP_ENDIAN. LLVM libc 22.1.8 sólo
// define LITTLE_ENDIAN, BIG_ENDIAN y BYTE_ORDER. Los pide libdispatch (src/transform.c).
#pragma once

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <endian.h>
#pragma clang diagnostic pop

// No se incluye <linux/byteorder/*_endian.h>: define además los __cpu_to_le32 y compañía para un solo orden
// (incluir los dos, el del kernel y el otro, no compila) y arrastra <linux/swab.h> a todo el que pida <endian.h>.
// Los valores salen del compilador (__ORDER_*_ENDIAN__, que valen lo mismo que los del kernel: 1234, 4321 y 3412)
// y no son números a mano; libc/tests/uapi_copias.c los compara con los de linux/byteorder/little_endian.h y
// big_endian.h.
#ifndef __LITTLE_ENDIAN
#define __LITTLE_ENDIAN __ORDER_LITTLE_ENDIAN__
#endif
#ifndef __BIG_ENDIAN
#define __BIG_ENDIAN __ORDER_BIG_ENDIAN__
#endif
#ifndef __PDP_ENDIAN
#define __PDP_ENDIAN __ORDER_PDP_ENDIAN__
#endif
#ifndef PDP_ENDIAN
#define PDP_ENDIAN __PDP_ENDIAN
#endif
#ifndef __BYTE_ORDER
#define __BYTE_ORDER __BYTE_ORDER__
#endif
