# ld80: las funciones de matemática que LLVM libc no tiene, de msun de FreeBSD

LLVM libc 22.1.8 no tiene estas funciones `long double` (formato x87 de 80 bits), que dan nombre al directorio:

- `sinl`, `cosl`;
- `expl`, `exp2l`, `expm1l`;
- `logl`, `log2l`, `log10l`, `log1pl`;
- `fmal`.

Las pide `Float80` de Swift: `stdlib/public/core/BuiltinMath.swift` y los witnesses de `Float80`
en el stdlib (#35).

Tampoco tiene estas `double`, que Swift Foundation reexporta:

- `acosh`, `asinh`, `atanh`, `cosh`, `sinh`, `tanh`;
- `erf`, `erfc`, `tgamma`, `lgamma`, `lgamma_r` (y `signgam`);
- `j0`, `j1`, `jn`, `y0`, `y1`, `yn` (Bessel);
- `sinpi`, `cospi`: no las pide Foundation, pero `tgamma` las usa.

**Decisión de William (B.3, 2026-11-16):** "le daria un comportamiento mas estable a ocmo es en
swift macos. apruebo este punto". Las opciones medidas están en el PoC del #35
(`/tmp/midland-35-ldpoc.txt`): x87 propio, msun de FreeBSD, o sacar `Float80` del stdlib.

## De dónde sale

- **FreeBSD `freebsd-src`, commit `c8341e61540641af9bc591794387e679c0a93513`.** Bajado de
  `raw.githubusercontent.com/freebsd/freebsd-src/<commit>/…`.
- **En `freebsd/`, sin tocar:**
  - `lib/msun/ld80/`: `s_expl.c`, `s_exp2l.c`, `s_logl.c`, `k_sinl.c`, `k_cosl.c`, `k_expl.h`,
    `e_rem_pio2l.h`;
  - `lib/msun/src/`: `s_sinl.c`, `s_cosl.c`, `s_fmal.c`, `k_rem_pio2.c`, `math_private.h`;
  - `lib/msun/src/`, las `double`: `e_acosh.c`, `s_asinh.c`, `e_atanh.c`, `e_cosh.c`, `e_sinh.c`, `s_tanh.c`, `s_erf.c`,
    `e_lgamma.c`, `e_lgamma_r.c`, `e_j0.c`, `e_j1.c`, `e_jn.c`, `s_sinpi.c`, `s_cospi.c`, y lo que usan: `k_exp.c`,
    `k_sin.c`, `k_cos.c`, `k_sinpi.h`, `k_cospi.h`;
  - `lib/msun/bsdsrc/`: `b_tgamma.c`, `b_exp.c`, `b_log.c`;
  - `lib/libc/include/fpmath.h` y `lib/libc/amd64/_fpmath.h`.
- **Licencias:** cada archivo conserva su encabezado.
  - BSD de 2 cláusulas: `s_expl.c`, `k_expl.h`, `s_exp2l.c`, `s_logl.c`, `s_sinl.c`, `s_cosl.c`,
    `s_fmal.c`, `s_sinpi.c`, `s_cospi.c`, `k_sinpi.h`, `k_cospi.h`, `k_exp.c`, `fpmath.h`, `_fpmath.h`.
  - BSD de 3 cláusulas: los tres de `bsdsrc/`.
  - El aviso de Sun Microsystems de fdlibm ("Permission to use, copy, modify, and distribute
    this software is freely granted, provided that this notice is preserved"): `k_sinl.c`,
    `k_cosl.c`, `e_rem_pio2l.h`, `k_rem_pio2.c`, `math_private.h`, y las demás `double`.
  - `just sdk` junta los avisos en `licenses/freebsd-msun.txt`.
  - No hay GPL ni LGPL. No hubo revisión legal.
- **`shim/` es nuestro:** lo mínimo para que msun compile sobre LLVM libc.
  - `math.h`: `__double_t` y `__float_t`.
  - `sys/types.h`: `u_int*_t` y los macros de `<sys/cdefs.h>` de FreeBSD.
  - `sys/endian.h` y `machine/endian.h`: `BYTE_ORDER`.

  No se instala: sólo lo ve este directorio.

## El único cambio: `fmal`

- **El bug** (`s_fmal.c:118`): `add_and_denormalize()` devuelve el resultado con `ldexp()`, la
  versión de `double`, y trunca el `long double` a 53 bits.
- **Medido contra MPFR** en el PoC: hasta 1024 ULP en cancelación (`a*b ≈ -c`) y 2,3e18 ULP en
  resultados subnormales.
- **El arreglo:** con `ldexpl` da 100 % correctamente redondeado.
- **Cómo se aplica:**
  - `s_fmal-ldexpl.patch` es el parche, documentado y con su porqué;
  - `apply_fmal_fix.py` lo aplica a una copia en el build, porque el host no tiene `patch`, y
    falla si la línea no está exactamente una vez;
  - el fuente de `freebsd/` queda intacto;
  - `git apply --check` del `.patch` y el script dan el mismo archivo.
- **No está reportado a FreeBSD.** Avisar es público y espera el OK de William.

## Build

- `meson.build` arma la biblioteca `midland-ld80`, que entra entera en `libmidland-c.a`
  (`link_whole`).
- Flags: código de FreeBSD sin el `-Werror` de C23, `gnu17` y `-ffp-contract=off`, porque msun
  cuenta con que las operaciones no se fusionen.
- Usa de LLVM libc: `frexpl`, `ldexpl`, `ilogbl`, `nextafterl`, `scalbn`, `floor`, `ldexp` y
  `fe*`.

## Test

- `tests/math_msun.c` compara las `double` con `tests/math_table.h`: 400 casos por función, generados una vez con MPFR
  (`tests/gen/math_table.c`). Lo medido: 1 ULP como máximo en las hiperbólicas, `erf` y `erfc`; 2 en `tgamma` y `lgamma`;
  4 en `j0`, `j1`, `y0`, `y1`; 8 en `jn`; 19 en `yn`, por su recurrencia. Cerca de un cero de la función vale el error
  absoluto. `tgamma` pierde precisión con x < -170, donde el resultado casi no entra en un `double`.
- `tests/ld80.c` compara las 10 funciones exportadas con `tests/ld80_table.h`, que tiene 2000
  casos por función, incluidos los difíciles del PoC.
- `expm1l` y `log1pl` no las pide `Float80`, pero salen de los mismos archivos (`s_expl.c`,
  `s_logl.c`) y quedan exportadas: llevan su tabla como las otras, con casos cerca de 0 (la zona
  de cancelación), subnormales y extremos. Sus tablas van al final del generador, así las de
  las otras 8 funciones no cambian (verificado: idénticas byte a byte).
- La tabla se generó **una vez** en el host con MPFR 4.2.2 (`tests/gen/ld80_table.c`): el
  resultado correctamente redondeado a 64 bits, con el rango de exponentes y los subnormales de
  x87. MPFR no entra en el binario ni en la suite.
- Criterio:
  - a lo sumo 1 ULP del correctamente redondeado;
  - `fmal`, exacto;
  - valores especiales.
- Controles negativos:
  - un `sinl` en `double` falla en 2000 de 2000 casos;
  - el `s_fmal.c` de FreeBSD sin el arreglo falla en los subnormales.
