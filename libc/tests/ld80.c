// Las funciones long double de src/math/ld80 (msun de FreeBSD) contra una tabla de resultados
// correctamente redondeados, generada una vez en el host con MPFR (tests/gen/ld80_table.c; MPFR
// no entra acá). Criterio, del PoC del #35 (/tmp/midland-35-ldpoc.txt, error máximo medido de
// msun: 0,77 ULP en sinl/cosl, 0,75 en exp/exp2, 0,51 en logs; fmal con el arreglo: 0,5):
// - sin, cos, exp, exp2, expm1, log, log2, log10, log1p: a lo sumo 1 ULP del correctamente redondeado (un
//   error < 1 ULP del valor real puede caer en el vecino);
// - fmal: exactamente el correctamente redondeado (fma es una sola operación con un redondeo).
// Además, valores especiales (NaN, ±inf, ±0) y un control de que fmal no pasa por double.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ld80_table.h"

static long double from_bits(struct ld80_bits b) {
  long double x = 0;
  memcpy(&x, &b.m, 8);
  memcpy((char *)&x + 8, &b.se, 2);
  return x;
}

// Distancia en ULP de 64 bits entre dos long double del mismo signo (0 si son iguales). Los
// long double positivos se ordenan como el entero (exponente << 63) | (mantisa sin el bit entero);
// la cuenta va en enteros de 128 bits: en long double, exponente · 2^63 (~2^77) no entra en los 64
// bits de mantisa y una diferencia de 1 ULP se pierde (medido: así el test no veía nada).
static long double ulps(long double a, long double b) {
  if (a == b)
    return 0;
  if (isnan(a) || isnan(b) || isinf(a) || isinf(b) || signbit(a) != signbit(b))
    return INFINITY;
  a = fabsl(a);
  b = fabsl(b);
  uint64_t ma, mb;
  uint16_t ea, eb;
  memcpy(&ma, &a, 8); memcpy(&ea, (char *)&a + 8, 2);
  memcpy(&mb, &b, 8); memcpy(&eb, (char *)&b + 8, 2);
  unsigned __int128 ia = ((unsigned __int128)ea << 63) | (ma & 0x7fffffffffffffffull);
  unsigned __int128 ib = ((unsigned __int128)eb << 63) | (mb & 0x7fffffffffffffffull);
  unsigned __int128 d = ia > ib ? ia - ib : ib - ia;
  return (long double)d;
}

static int fails;

static void run1(const char *name, long double (*fn)(long double), const struct ld80_case1 *t,
                 int n, long double tol) {
  int exact = 0;
  long double maxu = 0;
  for (int i = 0; i < n; i++) {
    long double x = from_bits(t[i].in), want = from_bits(t[i].out), got = fn(x);
    long double u = ulps(got, want);
    if (u == 0)
      exact++;
    if (u > maxu)
      maxu = u;
    if (u > tol && fails < 20) {
      printf("FALLA %s(%La) = %La, esperaba %La (%.0Lf ULP)\n", name, x, got, want, u);
      fails++;
    }
  }
  if (maxu > tol)
    fails++;
  printf("%-7s %d casos: %d correctamente redondeados (%.1f %%), máximo %.0Lf ULP del redondeado "
         "(tolerancia %.0Lf)\n", name, n, exact, 100.0 * exact / n, maxu, tol);
}

#define CHECK(c)                                                                                   \
  do {                                                                                             \
    if (!(c)) {                                                                                    \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #c);                                         \
      fails++;                                                                                     \
    }                                                                                              \
  } while (0)

int main(void) {
  enum { N = sizeof t_sinl / sizeof t_sinl[0] };
  run1("sinl", sinl, t_sinl, N, 1);
  run1("cosl", cosl, t_cosl, N, 1);
  run1("expl", expl, t_expl, N, 1);
  run1("exp2l", exp2l, t_exp2l, N, 1);
  run1("logl", logl, t_logl, N, 1);
  run1("log2l", log2l, t_log2l, N, 1);
  run1("log10l", log10l, t_log10l, N, 1);
  // También exportadas (están en s_expl.c y s_logl.c): con su tabla, igual que las otras.
  run1("expm1l", expm1l, t_expm1l, N, 1);
  run1("log1pl", log1pl, t_log1pl, N, 1);

  int exact = 0;
  long double maxu = 0;
  for (int i = 0; i < N; i++) {
    long double a = from_bits(t_fmal[i].a), b = from_bits(t_fmal[i].b), c = from_bits(t_fmal[i].c);
    long double want = from_bits(t_fmal[i].out), got = fmal(a, b, c), u = ulps(got, want);
    exact += u == 0;
    if (u > maxu) maxu = u;
    if (u != 0 && fails < 20) {
      printf("FALLA fmal(%La, %La, %La) = %La, esperaba %La\n", a, b, c, got, want);
      fails++;
    }
  }
  printf("fmal    %d casos: %d correctamente redondeados (%.1f %%), máximo %.0Lf ULP (tolerancia 0)\n",
         (int)N, exact, 100.0 * exact / N, maxu);

  // Controles de que el criterio ve los errores: la distancia en ULP de un vecino es 1 (normal y
  // subnormal), y sinl calculado en double (53 bits) falla contra la misma tabla.
  CHECK(ulps(nextafterl(1.0L, 2.0L), 1.0L) == 1 && ulps(0x1p-16440L, nextafterl(0x1p-16440L, 0)) == 1);
  int dbl_bad = 0;
  for (int i = 0; i < N; i++) {
    long double x = from_bits(t_sinl[i].in), want = from_bits(t_sinl[i].out);
    dbl_bad += ulps((long double)__builtin_sin((double)x), want) > 1;
  }
  printf("control: sinl en double queda a más de 1 ULP en %d de %d casos (tiene que ser > 0)\n",
         dbl_bad, (int)N);
  CHECK(dbl_bad > 0);

  // Valores especiales.
  CHECK(isnan(sinl(NAN)) && isnan(cosl(INFINITY)) && isnan(logl(-1.0L)));
  CHECK(sinl(0.0L) == 0 && !signbit(sinl(0.0L)) && signbit(sinl(-0.0L)));
  CHECK(cosl(0.0L) == 1 && expl(0.0L) == 1 && exp2l(10.0L) == 1024 && log2l(8.0L) == 3);
  CHECK(log10l(1000.0L) == 3 && logl(1.0L) == 0 && !signbit(logl(1.0L)));
  CHECK(isinf(expl(20000.0L)) && expl(-20000.0L) == 0 && isinf(exp2l(16384.0L)));
  CHECK(isinf(logl(0.0L)) && signbit(logl(0.0L)) && isinf(logl(INFINITY)));
  CHECK(fmal(2.0L, 3.0L, 1.0L) == 7 && isnan(fmal(INFINITY, 0.0L, 1.0L)));
  // fmal no pasa por double: el resultado conserva los 64 bits (el bug de s_fmal.c:118 truncaba).
  long double big = 1.0L + 0x1p-60L;
  CHECK(fmal(big, 1.0L, 0.0L) == big);
  CHECK(expm1l(1e-30L) == 1e-30L && log1pl(1e-30L) == 1e-30L);

  printf(fails ? "ld80: %d fallas\n" : "ld80: OK (10 funciones contra la tabla de MPFR, especiales)\n",
         fails);
  return fails ? 1 : 0;
}
