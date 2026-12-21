// Shim de <sys/endian.h> de FreeBSD para msun: los nombres de orden de bytes. math_private.h elige
// la variante del union de cada tipo con BYTE_ORDER == BIG_ENDIAN: sin estos tres, las dos ramas
// valen (0 == 0) y se redefinen. x86_64 es little-endian.
#pragma once
#include <stdint.h>
#define _LITTLE_ENDIAN 1234
#define _BIG_ENDIAN 4321
#define _BYTE_ORDER _LITTLE_ENDIAN
#ifndef LITTLE_ENDIAN
#define LITTLE_ENDIAN _LITTLE_ENDIAN
#endif
#ifndef BIG_ENDIAN
#define BIG_ENDIAN _BIG_ENDIAN
#endif
#ifndef BYTE_ORDER
#define BYTE_ORDER _BYTE_ORDER
#endif
