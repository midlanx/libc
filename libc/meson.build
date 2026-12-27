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
  'src/backtrace.c',
  'src/dirent.c',
  'src/dl_iterate_phdr.c',
  'src/fs.c',
  'src/fts.c',
  'src/locale.c',
  'src/pthread_cond.c',
  'src/pthread_mutex.c',
  'src/memstream.c',
  'src/net/dns.c',
  'src/net/ifaddrs.c',
  'src/net/inet.c',
  'src/net/netdb.c',
  'src/posix_spawn.c',
  'src/pwd.c',
  'src/socket.c',
  'src/sockopt.c',
  'src/spawn.c',
  'src/syslog.c',
  'src/tz.c',
  'src/xattr.c',
)
c_tests = [
  ['hello', 'hello.c'],
  ['pthread_cond', 'cond.c'],
  ['mutex', 'mutex.c'],
  ['dl_iterate_phdr', 'dl_iterate_phdr.c'],
  ['pwd', 'pwd.c'],
  ['users', 'users.c'],
  ['files_extra', 'files_extra.c'],
  ['misc_extra', 'misc_extra.c'],
  ['tz', 'tz.c'],
  ['spawn', 'spawn.c'],
  ['net', 'net.c'],
  ['dns', 'dns.c'],
  ['stdio_extra', 'stdio_extra.c'],
  ['fs_socket', 'fs_socket.c'],
  ['dirent', 'dirent.c'],
  ['locale', 'locale.c'],
  ['sys_param', 'sys_param.c'],
  ['headers_gnu', 'headers_gnu.c'],
  ['ld80', 'ld80.c'],
  ['math_msun', 'math_msun.c'],
  ['tsd', 'tsd.c'],
  ['memoria', 'memoria.c'],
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
# Las rutas de esta máquina no entran en lo compilado (los panics de Rust las guardan): va al SDK, que se publica.
# Se suman a los rustflags del .cargo/config.toml de cada crate.
cargo_build = 'RUSTC_BOOTSTRAP=1 cargo build --release --quiet --config "build.rustflags=[' + \
  '\'--remap-path-prefix=$HOME=/build\', \'--remap-path-prefix=$(rustc --print sysroot)=/rust\', ' + \
  '\'--remap-path-prefix=$1=/midlanx-libc\']"'

# El runtime de la isla en Rust (libc/rt): hilos, malloc, datos por thread y exit(). Se arma como un solo objeto
# con ld -r que deja globales sólo los símbolos de C de exports.txt, para que no choque con el Rust
# de una app en el mismo binario. Cargo decide si hace falta recompilar.
rt_obj = custom_target('libc-rt',
  output: 'libc-rt.o',
  input: files('rt/exports.txt'),
  command: [find_program('sh'), '-c',
    '(cd "$1/rt" && CARGO_TARGET_DIR="$2/rt-target" ' + cargo_build + ')' +
    ' && ld.lld -r --whole-archive "$2/rt-target/x86_64-unknown-linux-midland/release/liblibc_rt.a" -o "$2/libc-rt-todo.o"' +
    ' && llvm-objcopy --keep-global-symbols="$3" "$2/libc-rt-todo.o" "$4"',
    'sh', meson.current_source_dir(), meson.current_build_dir(), '@INPUT@', '@OUTPUT@'],
  build_always_stale: true)

midland_c = static_library('midland-c', sources, rt_obj, include_directories: inc, link_whole: ld80_lib)

# midlanx-core para los binarios sin Rust de Midland (libc/core): el malloc y los hilos que usa la isla. Aparte, no
# adentro de libmidland-c.a: una app con Rust de Midland trae la suya, y en un binario hay una sola.
core_lib = custom_target('midlanx-core',
  output: 'libmidlanx-core.a',
  input: files('core/exports.txt'),
  command: [find_program('sh'), '-c',
    '(cd "$1/core" && CARGO_TARGET_DIR="$2/core-target" ' + cargo_build + ')' +
    ' && ld.lld -r --whole-archive "$2/core-target/x86_64-unknown-linux-midland/release/libmidlanx_core_c.a" -o "$2/midlanx-core-todo.o"' +
    ' && llvm-objcopy --keep-global-symbols="$3" "$2/midlanx-core-todo.o" "$2/midlanx-core.o"' +
    ' && rm -f "$4" && llvm-ar rcsD "$4" "$2/midlanx-core.o"',
    'sh', meson.current_source_dir(), meson.current_build_dir(), '@INPUT@', '@OUTPUT@'],
  build_always_stale: true)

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

libc = declare_dependency(include_directories: inc, link_with: [midland_c, core_lib],
  link_args: ['-static', '-nostdlib'] + crt_begin + crt_end)
libcxx = declare_dependency(include_directories: inc, link_with: [midland_c, core_lib],
  link_args: ['-static', '-nostdlib'] + crt_begin + cxx_runtime + crt_end)

# Una app con Rust de Midland y C (tests/rust_c.c): el .a que saca cargo, tal cual, con su propia midlanx-core.
app_rust = []
foreach v : [['app-rust', ''], ['app-rust-sin-c-abi', '--no-default-features']]
  app_rust += custom_target(v[0],
    output: 'lib' + v[0] + '.a',
    command: [find_program('sh'), '-c',
      '(cd "$1/core" && CARGO_TARGET_DIR="$2/$3-target" ' + cargo_build + ' --features prueba $4)' +
      ' && cp "$2/$3-target/x86_64-unknown-linux-midland/release/libmidlanx_core_c.a" "$5"',
      'sh', meson.current_source_dir(), meson.current_build_dir(), v[0], v[1], '@OUTPUT@'],
    build_always_stale: true)
endforeach
rust_c_o = static_library('rust_c_main', 'tests/rust_c.c', include_directories: inc,
  implicit_include_directories: false)
rust_c = executable('rust_c', link_whole: rust_c_o, link_with: [app_rust[0], midland_c], link_language: 'c',
  link_args: ['-static', '-nostdlib'] + crt_begin + crt_end, link_depends: sysroot_libs)
test('rust_c', rust_c, suite: 'libc', timeout: 60)

# Dos midlanx-core en un binario serían dos heaps: no tiene que enlazar. La app trae la suya sin la feature c-abi, y el
# malloc de la libc trae la de libmidlanx-core.a. Falla si enlaza, o si no enlaza por otro motivo.
test('dos_core', find_program('sh'), suite: 'libc', timeout: 60, args: ['-c',
  'o="$1"; shift; if "$@" -o "$o" 2> "$o.txt"; then echo "FALLA: enlazó con dos midlanx-core"; exit 1; fi;' +
  ' cat "$o.txt"; grep -q "duplicate symbol: midlanx_core_heap" "$o.txt"',
  'sh', meson.current_build_dir() / 'dos_core', meson.get_compiler('c').cmd_array(),
  '--target=x86_64-unknown-linux-llvm', '-fuse-ld=lld', '-static', '-nostdlib', crt_begin,
  '-Wl,--whole-archive', rust_c_o, '-Wl,--no-whole-archive', app_rust[1], midland_c, core_lib, crt_end])

# El control de libc/tests/hilos.c: el mismo fuente con LLVM libc pura (sin libmidland-c), que
# tiene que fallar donde falla LLVM en un hilo que no creó (RFC 0001 §11). LLVM libc se compila sin malloc (el nuestro
# es de midlanx-core): acá lo pone tests/malloc_de_control.c, sólo para estos dos controles.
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

# backtrace pide libunwind: en C hay que enlazarla. -funwind-tables, por si el objetivo no las pone solas.
backtrace = executable('backtrace', 'tests/backtrace.c', dependencies: libcxx, c_args: ['-funwind-tables'],
  link_language: 'c', link_depends: sysroot_libs, implicit_include_directories: false)
test('backtrace', backtrace, suite: 'libc', timeout: 60)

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

# stdio_exit con el exit() de LLVM, sin libmidland-c (libc/patches/llvm/0004): el vaciado de los streams
# también desde el exit de LLVM, no sólo desde el de la isla.
stdio_exit_llvm = executable('stdio_exit_llvm', ['tests/stdio_exit.c', 'tests/malloc_de_control.c'], dependencies: libc_pura,
  link_depends: sysroot_libs, implicit_include_directories: false)
test('stdio_exit_llvm', stdio_exit_llvm, suite: 'libc', timeout: 60)

hilos_control = executable('hilos_control_llvm', ['tests/hilos.c', 'tests/malloc_de_control.c'], dependencies: libc_pura,
  c_args: ['-DCONTROL_LLVM'], link_depends: sysroot_libs, implicit_include_directories: false)
test('hilos_control_llvm', hilos_control, suite: 'libc', timeout: 120)
