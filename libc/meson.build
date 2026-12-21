project('midland-libc', 'c', 'cpp',
  version: '0.0.0',
  meson_version: '>= 1.3',
  default_options: [
    'c_std=c23',
    'cpp_std=c++26',
    'warning_level=3',
    'werror=true',
    'buildtype=release',
    'b_pie=false',
  ],
)

# La parte C23 de la libc de MidlandUI (ADR 0002). La base es LLVM libc en full build, que
# 'just llvm-libc' instala en build/sysroot; lo que falta sobre esa base se escribe acá.
# Se compila con el cross file que genera 'just libc': target x86_64-unknown-linux-llvm, headers
# de LLVM libc, enlace estático y nada de la libc del host.
#
# Organización: cada área vive en src/<área>/ con su propio meson.build, que agrega a
# `sources` (implementación) y a `c_tests` (pares [nombre, archivo en tests/]). include/ son
# overlays: cada header hace #include_next del de LLVM libc y agrega lo suyo.

sysroot = get_option('sysroot')
if sysroot == ''
  error('falta -Dsysroot: corré \'just libc\'')
endif
llvm_src = get_option('llvm_src')
if llvm_src == ''
  error('falta -Dllvm_src: corré \'just libc\'')
endif

inc = include_directories('include', 'src')

sources = files(
  'src/dirent.c',
  'src/dl_iterate_phdr.c',
  'src/fs.c',
  'src/locale.c',
  'src/pthread_cond.c',
  'src/pthread_mutex.c',
  'src/memstream.c',
  'src/pwd.c',
  'src/socket.c',
  'src/sockopt.c',
  'src/spawn.c',
  'src/syslog.c',
)
c_tests = [
  ['hello', 'hello.c'],
  ['pthread_cond', 'cond.c'],
  ['mutex', 'mutex.c'],
  ['dl_iterate_phdr', 'dl_iterate_phdr.c'],
  ['pwd', 'pwd.c'],
  ['stdio_extra', 'stdio_extra.c'],
  ['fs_socket', 'fs_socket.c'],
  ['dirent', 'dirent.c'],
  ['locale', 'locale.c'],
  ['sys_param', 'sys_param.c'],
  ['headers_gnu', 'headers_gnu.c'],
  ['ld80', 'ld80.c'],
  ['tsd', 'tsd.c'],
  ['hilos', 'hilos.c'],
  ['wait_macros', 'wait_macros.c'],
  ['salida_swift', 'salida_swift.c'],
  # El stdio según POSIX (anexo C.15; libc/patches/llvm): el lock del FILE recursivo, exit() y
  # fflush(NULL) vacían todos los FILE abiertos.
  ['stdio_lock', 'stdio_lock.c'],
  ['stdio_exit', 'stdio_exit.c'],
  ['stdio_fflush_null', 'stdio_fflush_null.c'],
  # Los overlays, los headers de LLVM libc y los del kernel que ahora incluyen, juntos y en los dos órdenes (C23;
  # la versión de C++23 está más abajo).
  ['uapi_includes', 'uapi_includes.c'],
  # <limits.h> no expone ARG_MAX, LINK_MAX ni NR_OPEN (no son invariantes en Linux).
  ['limits_kernel', 'limits_kernel.c'],
]
subdir('src/proc')
subdir('src/kernel')

subdir('src/math/ld80')
# El runtime de la isla en Rust (libc/rt): datos por thread y exit(). Se arma como un solo objeto
# con ld -r que deja globales sólo los símbolos de C de exports.txt, para que no choque con el Rust
# de una app en el mismo binario. Cargo decide si hace falta recompilar.
rt_obj = custom_target('libc-rt',
  output: 'libc-rt.o',
  input: files('rt/exports.txt'),
  command: [find_program('sh'), '-c',
    '(cd "$1/rt" && CARGO_TARGET_DIR="$2/rt-target" RUSTC_BOOTSTRAP=1 cargo build --release --quiet)' +
    ' && ld.lld -r --whole-archive "$2/rt-target/x86_64-unknown-linux-midland/release/liblibc_rt.a" -o "$2/libc-rt-todo.o"' +
    ' && llvm-objcopy --keep-global-symbols="$3" "$2/libc-rt-todo.o" "$4"',
    'sh', meson.current_source_dir(), meson.current_build_dir(), '@INPUT@', '@OUTPUT@'],
  build_always_stale: true)

midland_c = static_library('midland-c', sources, rt_obj, include_directories: inc, link_whole: ld80_lib)

# El control de la parte 10 de tests/tsd.c: la isla con `--features control-q1` (deshace el arreglo Q1
# de ensure_registered). Mismo comando, otro directorio de Cargo y otro objeto.
rt_obj_q1 = custom_target('libc-rt-control-q1',
  output: 'libc-rt-control-q1.o',
  input: files('rt/exports.txt'),
  command: [find_program('sh'), '-c',
    '(cd "$1/rt" && CARGO_TARGET_DIR="$2/rt-target-q1" RUSTC_BOOTSTRAP=1 cargo build --release --quiet --features control-q1)' +
    ' && ld.lld -r --whole-archive "$2/rt-target-q1/x86_64-unknown-linux-midland/release/liblibc_rt.a" -o "$2/libc-rt-q1-todo.o"' +
    ' && llvm-objcopy --keep-global-symbols="$3" "$2/libc-rt-q1-todo.o" "$4"',
    'sh', meson.current_source_dir(), meson.current_build_dir(), '@INPUT@', '@OUTPUT@'],
  build_always_stale: true)
midland_c_q1 = static_library('midland-c-control-q1', sources, rt_obj_q1, include_directories: inc,
  link_whole: ld80_lib)

# El orden importa: crt1 y crti antes de los objetos; libc, libm, builtins y crtn al final. Para
# C++, libc++, libc++abi y libunwind (LLVM, estáticos) van antes de libc.a porque dependen de ella.
# Los builtins de compiler-rt cubren lo que el compilador llama solo (división de 128 bits en
# <format>, por ejemplo).
crt_begin = [sysroot / 'lib/crt1.o', sysroot / 'lib/crti.o']
crt_end = [sysroot / 'lib/libc.a', sysroot / 'lib/libm.a',
           sysroot / 'lib/libclang_rt.builtins-x86_64.a', sysroot / 'lib/crtn.o']
cxx_runtime = [sysroot / 'lib/libc++.a', sysroot / 'lib/libc++abi.a', sysroot / 'lib/libunwind.a']
# Las bibliotecas del sysroot entran por link_args, que Meson no vigila: sin link_depends, después de
# 'just llvm-libc' (LLVM libc con otros parches) las pruebas quedaban enlazadas con la libc.a vieja.
sysroot_libs = crt_begin + crt_end + cxx_runtime

libc = declare_dependency(include_directories: inc, link_with: midland_c,
  link_args: ['-static', '-nostdlib'] + crt_begin + crt_end)
libcxx = declare_dependency(include_directories: inc, link_with: midland_c,
  link_args: ['-static', '-nostdlib'] + crt_begin + cxx_runtime + crt_end)

# El control de libc/tests/hilos.c: el mismo fuente con LLVM libc pura (sin libmidland-c), que
# tiene que fallar donde falla LLVM en un hilo que no creó (RFC 0001 §11).
libc_pura = declare_dependency(include_directories: inc, link_args: ['-static', '-nostdlib'] + crt_begin + crt_end)

# implicit_include_directories: false en todos los tests. El directorio de build tiene
# ejecutables con nombres como 'mutex': con el -I. implícito de Meson, '#include <mutex>' en C++
# resolvería a ese binario en vez de al header de libc++.
foreach t : c_tests
  exe = executable(t[0], 'tests' / t[1], dependencies: libc, implicit_include_directories: false,
    link_depends: sysroot_libs)
  test(t[0], exe, suite: 'libc', timeout: 60)
endforeach

cxx = executable('cxx', 'tests/cxx.cpp', dependencies: libcxx, implicit_include_directories: false,
  link_depends: sysroot_libs)
test('cxx', cxx, suite: 'libc', timeout: 60)

# Lo mismo que uapi_includes, en C++23 (libc++, Mesa y Swift lo incluyen desde C++).
uapi_includes_cxx = executable('uapi_includes_cxx', 'tests/uapi_includes.cpp', dependencies: libcxx,
  link_depends: sysroot_libs, implicit_include_directories: false)
test('uapi_includes_cxx', uapi_includes_cxx, suite: 'libc', timeout: 60)

# L2: lo que la libc copia de la UAPI porque el header del kernel choca con el de LLVM libc (elf.h, time.h,
# sys/resource.h, y struct itimerspec), contra el header del kernel en un TU aparte
# que no incluye ningún header de la libc (libc/tests/uapi_copias.h). Nada diverge en silencio.
uapi_copias = executable('uapi_copias',
  ['tests/uapi_copias.c', 'tests/uapi_copias_libc.c', 'tests/uapi_copias_kernel.c',
   'tests/uapi_copias_kernel_big.c'],
  dependencies: libc, link_depends: sysroot_libs, implicit_include_directories: false)
test('uapi_copias', uapi_copias, suite: 'libc', timeout: 60)

# L2: lo que la libc y la isla copian o escriben a mano sin header UAPI instalado (MNT_*, MSG_*, SOCK_*, DT_*, el
# tamaño del sigset, MAX_ERRNO, CPUCLOCK_*, TASK_COMM_LEN y el NSIG de rt/src/abi.rs), contra el fuente del kernel
# fijado (-Dkernel_src, que 'just libc' pasa). Sin él, sale con 77: SKIP, nunca OK.
uapi_fuente = executable('uapi_fuente', 'tests/uapi_fuente.c', dependencies: libc,
  link_depends: sysroot_libs, implicit_include_directories: false)
test('uapi_fuente', uapi_fuente, args: [get_option('kernel_src'), files('rt/src/abi.rs')], suite: 'libc', timeout: 60)

# Lo que la isla lee de la estructura privada de LLVM libc, contra el header de LLVM fijado y parcheado, el mismo
# fuente que se compiló en libc.a (libc/tests/llvm_layout.cpp): falla al compilar si una versión nueva lo mueve.
llvm_layout = executable('llvm_layout', 'tests/llvm_layout.cpp', dependencies: libcxx,
  link_depends: sysroot_libs, implicit_include_directories: false,
  cpp_args: ['-isystem' + llvm_src / 'libc',
             '-DLIBC_NAMESPACE=__llvm_libc_22_1_8_', '-DLIBC_FULL_BUILD'])
test('llvm_layout', llvm_layout, suite: 'libc', timeout: 60)

# El control de la parte 10 de tsd: con la isla sin el arreglo Q1, exit() se cuelga; el test pasa sólo si
# la parte 10 ve el cuelgue (COLGADO, a los 5 s).
libc_q1 = declare_dependency(include_directories: inc, link_with: midland_c_q1,
  link_args: ['-static', '-nostdlib'] + crt_begin + crt_end)
tsd_q1 = executable('tsd_control_q1', 'tests/tsd.c', dependencies: libc_q1, c_args: ['-DCONTROL_Q1'],
  link_depends: sysroot_libs, implicit_include_directories: false)
test('tsd_control_q1', tsd_q1, args: ['10'], suite: 'libc', timeout: 60)

# stdio_exit con el exit() de LLVM, sin libmidland-c (libc/patches/llvm/0004): el vaciado de los streams
# también desde el exit de LLVM, no sólo desde el de la isla.
stdio_exit_llvm = executable('stdio_exit_llvm', 'tests/stdio_exit.c', dependencies: libc_pura,
  link_depends: sysroot_libs, implicit_include_directories: false)
test('stdio_exit_llvm', stdio_exit_llvm, suite: 'libc', timeout: 60)

hilos_control = executable('hilos_control_llvm', 'tests/hilos.c', dependencies: libc_pura,
  c_args: ['-DCONTROL_LLVM'], link_depends: sysroot_libs, implicit_include_directories: false)
test('hilos_control_llvm', hilos_control, suite: 'libc', timeout: 120)
