// Generador de libc/tests/math_table.h: entradas y resultados correctamente redondeados a double de las funciones de
// msun que LLVM libc no tiene (libc/src/math/ld80/README.md), con MPFR del host. Como ld80_table.c: se corre una vez, y
// MPFR no entra en el binario ni en la suite.
//   clang -O2 libc/tests/gen/math_table.c -o /tmp/math_table -l:libmpfr.so.6 -l:libgmp.so.10 -lm
//   /tmp/math_table > libc/tests/math_table.h
#include <math.h>
#include <stdint.h>
#include <stdio.h>

typedef struct { long prec; int sign; long exp; void *d; } mpfr_struct;
typedef mpfr_struct mpfr_t[1];
typedef mpfr_struct *mpfr_ptr;
typedef const mpfr_struct *mpfr_srcptr;
typedef int f1(mpfr_ptr, mpfr_srcptr, int);
typedef int fn(mpfr_ptr, long, mpfr_srcptr, int);
extern void mpfr_init2(mpfr_ptr, long);
extern void mpfr_clear(mpfr_ptr);
extern int mpfr_set_d(mpfr_ptr, double, int);
extern double mpfr_get_d(mpfr_srcptr, int);
extern f1 mpfr_acosh, mpfr_asinh, mpfr_atanh, mpfr_cosh, mpfr_sinh, mpfr_tanh, mpfr_erf, mpfr_erfc, mpfr_gamma,
    mpfr_j0, mpfr_j1, mpfr_y0, mpfr_y1;
extern fn mpfr_jn, mpfr_yn;
extern int mpfr_lgamma(mpfr_ptr, int *, mpfr_srcptr, int);
extern int mpfr_set_emin(long);
extern int mpfr_set_emax(long);
extern int mpfr_check_range(mpfr_ptr, int, int);
extern int mpfr_subnormalize(mpfr_ptr, int, int);
extern const char *mpfr_get_version(void);

enum { N = 400, RNDN = 0 };

static uint64_t rng = 0x4d69646c616e6455ull; // "MidlandU"
static double uni(double a, double b) {
  rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
  return a + (b - a) * ((double)(rng >> 11) / 0x1p53);
}
static double logu(double a, double b) { return exp(uni(log(a), log(b))); } // log-uniforme
static double sgn(double x) { return uni(0, 1) < 0.5 ? -x : x; }

static int lgamma_abs(mpfr_ptr r, mpfr_srcptr x, int rnd) {
  int sign;
  return mpfr_lgamma(r, &sign, x, rnd);
}

static void row(f1 *f, fn *g, long n, double x) {
  mpfr_t a, r;
  mpfr_init2(a, 53);
  mpfr_init2(r, 53);
  mpfr_set_d(a, x, RNDN);
  int t = f ? f(r, a, RNDN) : g(r, n, a, RNDN);
  t = mpfr_check_range(r, t, RNDN);
  mpfr_subnormalize(r, t, RNDN);
  double y = mpfr_get_d(r, RNDN);
  if (g)
    printf("  {%ld, %a, ", n, x);
  else
    printf("  {0, %a, ", x);
  if (isinf(y))
    printf("%sHUGE_VAL},\n", y < 0 ? "-" : "");
  else
    printf("%a},\n", y);
  mpfr_clear(a);
  mpfr_clear(r);
}

// Cada función: un tercio de valores chicos y dos de su rango interesante.
static void table(const char *name, f1 *f, fn *g, double lo, double hi, double tiny, int negative) {
  printf("static const struct math_case t_%s[%d] = {\n", name, N);
  for (int i = 0; i < N; i++) {
    double x = i % 3 == 0 && tiny > 0 ? logu(tiny, 1) : uni(lo, hi);
    if (negative)
      x = sgn(x);
    row(f, g, g ? (long)uni(2, 40) : 0, x);
  }
  printf("};\n");
}

int main(void) {
  mpfr_set_emin(-1073);
  mpfr_set_emax(1024);
  printf("// GENERADO por libc/tests/gen/math_table.c con MPFR %s: no editar a mano.\n"
         "// %d casos por función; resultado correctamente redondeado a double.\n\n"
         "#pragma once\n#include <math.h>\n\nstruct math_case { int n; double in, out; };\n\n",
         mpfr_get_version(), N);
  table("acosh", mpfr_acosh, 0, 1, 50, 0, 0);
  table("asinh", mpfr_asinh, 0, 0, 50, 1e-300, 1);
  table("atanh", mpfr_atanh, 0, 0, 1, 1e-300, 1);
  table("cosh", mpfr_cosh, 0, 0, 711, 1e-300, 1);
  table("sinh", mpfr_sinh, 0, 0, 711, 1e-300, 1);
  table("tanh", mpfr_tanh, 0, 0, 25, 1e-300, 1);
  table("erf", mpfr_erf, 0, 0, 6.5, 1e-300, 1);
  table("erfc", mpfr_erfc, 0, 0, 27, 1e-300, 1);
  table("tgamma", mpfr_gamma, 0, 0, 172, 1e-300, 1);
  table("lgamma", lgamma_abs, 0, 0, 1000, 1e-300, 1);
  table("j0", mpfr_j0, 0, 0, 1000, 1e-300, 1);
  table("j1", mpfr_j1, 0, 0, 1000, 1e-300, 1);
  table("y0", mpfr_y0, 0, 0, 1000, 1e-300, 0);
  table("y1", mpfr_y1, 0, 0, 1000, 1e-300, 0);
  table("jn", 0, mpfr_jn, 0, 100, 1e-3, 1);
  table("yn", 0, mpfr_yn, 0, 100, 1e-3, 0);
}
