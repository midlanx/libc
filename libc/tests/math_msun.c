// Las funciones double de msun que LLVM libc no tiene (src/math/ld80/README.md) contra una tabla de resultados
// correctamente redondeados, generada una vez con MPFR (tests/gen/math_table.c).
//
// Cerca de un cero de la función (j0, y1, lgamma…) el error relativo no tiene cota: ahí vale el absoluto. Un caso pasa
// si está a `tol` ULP o menos, o a menos de `abs` del resultado.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "math_table.h"

static int fails;
#define CHECK(c)                                          \
  do {                                                    \
    if (!(c)) {                                           \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #c); \
      fails++;                                            \
    }                                                     \
  } while (0)

// Los double ordenados como enteros: la diferencia es la distancia en ULP.
static double ulps(double a, double b) {
  if (a == b)
    return 0;
  if (isnan(a) || isnan(b))
    return INFINITY;
  int64_t ia, ib;
  memcpy(&ia, &a, 8);
  memcpy(&ib, &b, 8);
  ia = ia < 0 ? INT64_MIN - ia : ia;
  ib = ib < 0 ? INT64_MIN - ib : ib;
  return fabs((double)(ia - ib));
}

static int misses(double (*f)(double), double (*g)(int, double), const struct math_case *t, int n, double tol,
                  double abs, double *worst) {
  int bad = 0;
  for (int i = 0; i < n; i++) {
    double got = f != nullptr ? f(t[i].in) : g(t[i].n, t[i].in), u = ulps(got, t[i].out);
    if (u <= tol || fabs(got - t[i].out) <= abs) {
      if (u <= tol && u > *worst)
        *worst = u;
      continue;
    }
    if (bad++ < 3)
      printf("  (%d, %a) = %a, esperaba %a (%.0f ULP)\n", t[i].n, t[i].in, got, t[i].out, u);
  }
  return bad;
}

enum { N = sizeof t_acosh / sizeof t_acosh[0] };
static void run(const char *name, double (*f)(double), double (*g)(int, double), const struct math_case *t, double tol,
                double abs) {
  double worst = 0;
  int bad = misses(f, g, t, N, tol, abs, &worst);
  printf("%-7s %d casos, máximo %.0f ULP (tolerancia %.0f, absoluta %g), %d fuera\n", name, N, worst, tol, abs, bad);
  fails += bad != 0;
}
#define RUN(f, tol, abs) run(#f, f, nullptr, t_##f, tol, abs)
#define RUN_N(f, tol, abs) run(#f, nullptr, f, t_##f, tol, abs)

static double float_tanh(double x) { return (double)tanhf((float)x); }

int main(void) {
  RUN(acosh, 2, 0);
  RUN(asinh, 2, 0);
  RUN(atanh, 2, 0);
  RUN(cosh, 2, 0);
  RUN(sinh, 2, 0);
  RUN(tanh, 2, 0);
  RUN(erf, 2, 0);
  RUN(erfc, 2, 0);
  RUN(tgamma, 2, 0x1p-1060); // con x < -170 el resultado casi no entra en un double, y pierde precisión en el camino
  RUN(lgamma, 4, 0x1p-52);
  RUN(j0, 4, 0x1p-52);
  RUN(j1, 4, 0x1p-52);
  RUN(y0, 4, 0x1p-52);
  RUN(y1, 4, 0x1p-52);
  RUN_N(jn, 8, 0x1p-50);
  RUN_N(yn, 32, 0x1p-50); // n pasos de recurrencia, cada uno con su redondeo

  // El signo de gamma va aparte del logaritmo.
  int sign = 0;
  CHECK(lgamma_r(-0.5, &sign) > 0 && sign == -1);
  CHECK(lgamma_r(4, &sign) == log(6) && sign == 1);
  CHECK(lgamma(-0.5) > 0 && signgam == -1);

  // Valores especiales.
  CHECK(isnan(acosh(0.5)) && acosh(1) == 0 && isinf(atanh(1)) && isnan(atanh(2)));
  CHECK(signbit(sinh(-0.0)) && signbit(tanh(-0.0)) && signbit(asinh(-0.0)) && cosh(0) == 1);
  CHECK(tanh(INFINITY) == 1 && isinf(cosh(1000)) && isinf(-sinh(-1000)));
  CHECK(erf(INFINITY) == 1 && erfc(INFINITY) == 0 && erfc(-INFINITY) == 2);
  CHECK(tgamma(5) == 24 && isinf(tgamma(0)) && isnan(tgamma(-1)) && isinf(tgamma(200)));
  CHECK(j0(0) == 1 && j1(0) == 0 && isinf(-y0(0)) && isnan(y1(-1)) && jn(0, 3.0) == j0(3.0) && yn(1, 3.0) == y1(3.0));

  CHECK(sinpi(0.5) == 1 && sinpi(1e15) == 0 && cospi(1) == -1 && cospi(0.5) == 0 && isnan(sinpi(INFINITY)));

  // Control: la tabla distingue un resultado en float del de double.
  int bad = 0;
  for (int i = 0; i < N; i++)
    bad += ulps(float_tanh(t_tanh[i].in), t_tanh[i].out) > 2;
  printf("control: tanh en float queda afuera en %d de %d (tiene que ser > 0)\n", bad, (int)N);
  CHECK(bad > 0);

  printf(fails ? "math_msun: %d fallas\n" : "math_msun: OK\n", fails);
  return fails != 0;
}
