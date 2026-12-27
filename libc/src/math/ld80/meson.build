# Las 8 funciones long double de 80 bits (x87) que pide Float80 de Swift y que LLVM libc 22.1.8 no
# tiene, tomadas de msun de FreeBSD (decisión de William, B.3). Ver README.md: origen, commit,
# licencias y el arreglo de fmal. Exporta también expm1l y log1pl (están en los mismos archivos).
#
# Suma las double que LLVM libc 22.1.8 no tiene (acosh, sinh, erf, tgamma, Bessel…), del mismo commit: las reexporta
# Swift Foundation. b_tgamma.c incluye b_exp.c y b_log.c.
#
# Es una biblioteca aparte con sus propios flags: es código de FreeBSD sin tocar (gnu17, sin
# -Werror de C23) y -ffp-contract=off (msun cuenta con que las operaciones no se fusionen).
msun = 'freebsd/lib/msun'
ld80_fmal = custom_target('s_fmal_ldexpl.c',
  input: msun / 'src/s_fmal.c',
  output: 's_fmal_ldexpl.c',
  command: [find_program('python3'), files('apply_fmal_fix.py'), '@INPUT@', '@OUTPUT@'],
)
ld80_lib = static_library('midland-ld80',
  files(
    msun / 'ld80/s_expl.c',
    msun / 'ld80/s_exp2l.c',
    msun / 'ld80/s_logl.c',
    msun / 'ld80/k_sinl.c',
    msun / 'ld80/k_cosl.c',
    msun / 'src/s_sinl.c',
    msun / 'src/s_cosl.c',
    msun / 'src/k_rem_pio2.c',
    msun / 'src/e_acosh.c',
    msun / 'src/s_asinh.c',
    msun / 'src/e_atanh.c',
    msun / 'src/e_cosh.c',
    msun / 'src/e_sinh.c',
    msun / 'src/s_tanh.c',
    msun / 'src/s_erf.c',
    msun / 'bsdsrc/b_tgamma.c',
    msun / 'src/e_lgamma.c',
    msun / 'src/e_lgamma_r.c',
    msun / 'src/e_j0.c',
    msun / 'src/e_j1.c',
    msun / 'src/e_jn.c',
    msun / 'src/k_exp.c',
    msun / 'src/s_sinpi.c',
    msun / 'src/s_cospi.c',
    msun / 'src/k_sin.c',
    msun / 'src/k_cos.c',
    'signgam.c',
  ) + [ld80_fmal],
  # shim/ primero: su <math.h> y <sys/types.h> hacen include_next al de la libc.
  include_directories: [include_directories('shim', msun / 'src', msun / 'ld80',
                          'freebsd/lib/libc/include', 'freebsd/lib/libc/amd64'), inc],
  c_args: ['-ffp-contract=off', '-w'],
  override_options: ['c_std=gnu17', 'warning_level=0', 'werror=false'],
)
