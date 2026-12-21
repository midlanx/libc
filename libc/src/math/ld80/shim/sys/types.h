// Shim de <sys/types.h> para msun: el de nuestra libc más lo de BSD que msun usa (u_int*_t y los
// macros de <sys/cdefs.h> de FreeBSD). No se instala: sólo lo ve ld80/.
#pragma once
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-include-next"
#include_next <sys/types.h>
#pragma clang diagnostic pop
#include <stdint.h>
// math_private.h usa __double_t/__float_t sin incluir <math.h>: en FreeBSD llegan por acá.
#include <math.h>
typedef uint8_t u_int8_t;
typedef uint16_t u_int16_t;
typedef uint32_t u_int32_t;
typedef uint64_t u_int64_t;
typedef unsigned int u_int;
#define __CONCAT1(x, y) x##y
#define __CONCAT(x, y) __CONCAT1(x, y)
#define __always_inline inline __attribute__((always_inline))
#define __unused __attribute__((unused))
#define __weak_reference(a, b)
#define __strong_reference(a, b)
#define __predict_false(e) __builtin_expect((e), 0)
#define __predict_true(e) __builtin_expect((e), 1)
