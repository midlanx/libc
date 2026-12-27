# midlanx/libc — command runner (https://github.com/casey/just)
#
#   just              lista las recetas
#
# midlanx-libc: LLVM libc 22.1.8 en full build, la parte C23 (libc/) y la isla en Rust (libc/rt) sobre midlanx-core, y
# libc++ sobre ella. Lo compilado de acá (build/sysroot, build/libc/libmidland-c.a y build/libc/libmidlanx-core.a) y los overlays de libc/include los usan
# midlanx/core (las pruebas que se enlazan con C), el runtime de Swift y lo que se enlace con C.
#
# Desde un clon limpio, en orden: just llvm-fetch · kernel-headers · llvm-libc · libcxx · libc (o `just setup`).
#
# Sin submódulos:
# - LLVM sale del tarball de su release (llvm-project-<versión>.src.tar.xz), con el sha256 fijado acá y la firma GPG
#   del release verificada, igual que el toolchain de Swift. Los parches de libc/patches/llvm van sobre la copia
#   extraída (build/llvm-src), nunca sobre algo compartido.
# - Los headers de la UAPI del kernel salen del release de midlanx/core-generator (UAPI.headers.tar.zst, con el sha256
#   fijado acá): son la salida de `make headers_install` del mismo kernel del que sale midland-uapi, y su CI los compara
#   con los tipos de Rust. Compilar la libc no pide un árbol del kernel.
# - libc/rt (la isla en Rust) depende sólo de midland-uapi (la UAPI del kernel fijado) y de core, con build-std. Los
#   hilos y el malloc los llama por ABI de C: los pone midlanx-core, por git y con el commit fijado (libc/core).
#
# Regla: acá no hay scripts .sh sueltos. Todo comando del proyecto vive en un justfile.

set shell := ["bash", "-uc"]

root  := justfile_directory()

# LLVM fijado: la versión del release y el sha256 de su tarball. Cambiar la versión invalida lo medido hasta re-medir,
# y el alias de check-isla (_ZN19__llvm_libc_22_1_8_…) lleva la versión: se cambia junto.
llvm_version := "22.1.8"
llvm_sha256  := "922f1817a0df7b1489272d18134ee0087a8b068828f87ac63b9861b1a9965888"
# La llave que firmó el release (Douglas Yung, release manager de LLVM 22), de https://releases.llvm.org/release-keys.asc.
llvm_key     := "FFB3368980F3E6BB5737145A316C56D064CACBA5"

# El compilador fijado: la versión mayor de clang/lld/llvm-* con la que se compila todo acá y que el SDK exige a
# quien lo use (su cross file pide clang-23, y Meson falla si no está). Los binarios con la versión en el nombre los
# instalan Fedora y apt.llvm.org (el mismo LLVM 23 del CI de core-generator). isla.just tiene su llvm-nm-23: se
# cambian juntos.
llvm_cc := "23"
cc  := "clang-" + llvm_cc
cxx := "clang++-" + llvm_cc

# El release de midlanx/core-generator: los headers de la UAPI en C y el crate midland-uapi (libc/rt/Cargo.toml) son de la
# misma versión, o sea del mismo kernel. Se cambian juntos: check-uapi falla si no.
uapi_version := "0.1.0-rc.2"
uapi_headers_sha256 := "16c55ffd54dedf2be11aaefb9df1183a829fed29d72d413a00992f118944eb8e"

# Un clon de midlanx/core-generator al lado de este: la fuente del toolchain y el target de Rust, y del kernel fijado.
generador := root / ".." / "core-generator"
# El fuente del kernel fijado: sólo para tests/uapi_fuente.c, que compara lo que la libc copia y no tiene header UAPI.
kernel := env_var_or_default("MIDLANX_LINUX", generador / "ir" / "linux")

# El contrato de la isla (check-isla): en su propio archivo, porque también viaja en el SDK.
import 'isla.just'

[private]
default:
    @just --list --unsorted

# ─────────────────────────────────────────────────────────────
# Puesta en marcha. Paquetes del host: clang, lld, llvm (llvm-ar, llvm-nm), cmake, meson, ninja, curl, gpg, xz,
# make; Rust con rustup (rust-toolchain.toml).
# ─────────────────────────────────────────────────────────────

[doc("Desde cero: LLVM (tarball firmado), los headers del kernel, LLVM libc, libc++ y nuestra libc")]
setup: llvm-fetch kernel-headers llvm-libc libcxx libc

# Baja el tarball del release de LLVM a build/dl (una sola vez), verifica el sha256 fijado y la firma GPG del release
# con la llave fijada, en un keyring temporal (no toca el del usuario). Si el sha256 no coincide, falla y lo borra.
[doc("Baja el tarball de LLVM del release, con el sha256 y la firma GPG verificados")]
llvm-fetch:
    #!/usr/bin/env bash
    set -euo pipefail
    cd "{{root}}"
    dl=build/dl; tar="llvm-project-{{llvm_version}}.src.tar.xz"
    url="https://github.com/llvm/llvm-project/releases/download/llvmorg-{{llvm_version}}/$tar"
    mkdir -p "$dl"
    if [[ ! -f "$dl/$tar" ]]; then
      curl -fL --retry 3 -o "$dl/$tar.part" "$url"
      mv "$dl/$tar.part" "$dl/$tar"
    fi
    curl -fsSL --retry 3 -o "$dl/$tar.sig" "$url.sig"
    curl -fsSL --retry 3 -o "$dl/llvm-release-keys.asc" https://releases.llvm.org/release-keys.asc
    sha=$(sha256sum "$dl/$tar" | cut -d' ' -f1)
    if [[ "$sha" != "{{llvm_sha256}}" ]]; then
      rm -f -- "${dl:?}/${tar:?}"
      echo "FALLA: el sha256 de $tar era $sha, no {{llvm_sha256}} (borrado)" >&2; exit 1
    fi
    g=$(mktemp -d); trap 'rm -rf -- "${g:?}"' EXIT
    gpg -q --homedir "$g" --import "$dl/llvm-release-keys.asc" 2>/dev/null
    firma=$(gpg --homedir "$g" --status-fd 1 --verify "$dl/$tar.sig" "$dl/$tar" 2>/dev/null | sed -n 's/^\[GNUPG:\] VALIDSIG \([0-9A-F]*\) .*/\1/p')
    [[ "$firma" == "{{llvm_key}}" ]] || { echo "FALLA: la firma de $tar no es de la llave {{llvm_key}} (es '${firma:-ninguna}')" >&2; exit 1; }
    echo "==> $tar: sha256 y firma buenos ({{llvm_key}})"

# Los headers de la UAPI del kernel fijado (linux/futex.h, asm/unistd.h…) en build/sysroot/include: los piden LLVM
# libc, la parte C23, libc++, Mesa y Swift. Si el sha256 no coincide, falla y borra lo bajado.
[doc("Instala en build/sysroot los headers de la UAPI del release de core-generator, con el sha256 verificado")]
kernel-headers:
    #!/usr/bin/env bash
    set -euo pipefail
    cd "{{root}}"
    dl=build/dl; tar="UAPI-{{uapi_version}}.headers.tar.zst"
    mkdir -p "$dl" build/sysroot
    if [[ ! -f "$dl/$tar" ]]; then
      curl -fL --retry 3 -o "$dl/$tar.part" \
        "https://github.com/midlanx/core-generator/releases/download/v{{uapi_version}}/UAPI.headers.tar.zst"
      mv "$dl/$tar.part" "$dl/$tar"
    fi
    sha=$(sha256sum "$dl/$tar" | cut -d' ' -f1)
    if [[ "$sha" != "{{uapi_headers_sha256}}" ]]; then
      rm -f -- "${dl:?}/${tar:?}"
      echo "FALLA: el sha256 de $tar era $sha, no {{uapi_headers_sha256}} (borrado)" >&2; exit 1
    fi
    tar --zstd -xf "$dl/$tar" -C build/sysroot
    echo "==> headers de la UAPI de core-generator {{uapi_version}}: $(tar --zstd -tf "$dl/$tar" | grep -c '\.h$')"

# ─────────────────────────────────────────────────────────────
# La libc: LLVM libc (full build) + la parte C23 + la isla en Rust, y libc++ sobre ella.
# ─────────────────────────────────────────────────────────────

# Compila LLVM libc en full build y la instala en build/sysroot (headers, libc.a, crt1.o).
# Sin Scudo: esta libc.a no define malloc ni free. Los pone la isla (libc/rt/src/memoria.rs) con el malloc de
# midlanx-core, el único heap del proceso.
[doc("Compila e instala LLVM libc (full build, sin malloc, y los builtins) en build/sysroot")]
llvm-libc:
    #!/usr/bin/env bash
    set -euo pipefail
    cd "{{root}}"
    tar="build/dl/llvm-project-{{llvm_version}}.src.tar.xz"
    [[ -f "$tar" ]] || { echo "sin LLVM — corré 'just llvm-fetch'" >&2; exit 1; }
    [[ -f build/sysroot/include/linux/futex.h ]] || { echo "sin los headers del kernel — corré 'just kernel-headers'" >&2; exit 1; }
    # Los parches de midlanx-libc a LLVM libc (libc/patches/llvm, numerados; anexo C.15 del RFC 0001) van sobre la
    # copia extraída del tarball (build/llvm-src), que es un repo de git propio: cada parche se aplica en orden y se
    # saltea si ya está. Si cambia la versión, la copia se rehace; si cambian los parches, vuelve a su commit base y
    # se aplican todos (ninja recompila sólo lo que tocan). libc++ se compila de la misma copia (los parches sólo
    # tocan libc/).
    src=build/llvm-src
    sello="$(cat libc/patches/llvm/*.patch | sha256sum | cut -c1-64)"
    if [[ "$(cat "$src/.midlanx-llvm" 2>/dev/null)" != "{{llvm_sha256}}" ]]; then
      echo "==> LLVM {{llvm_version}} del tarball → $src"
      rm -rf -- "${src:?}"; mkdir -p "$src"
      p="llvm-project-{{llvm_version}}.src"
      tar -xJf "$tar" -C "$src" --strip-components=1 \
        "$p/libc" "$p/runtimes" "$p/cmake" "$p/llvm/cmake" "$p/llvm/utils/lit" "$p/llvm/utils/llvm-lit" \
        "$p/third-party" "$p/compiler-rt" "$p/libcxx" "$p/libcxxabi" "$p/libunwind"
      git -C "$src" init -q
      git -C "$src" add -A
      git -C "$src" -c user.name=midlanx -c user.email=midlanx@localhost commit -q -m "llvm-project {{llvm_version}}"
      echo "{{llvm_sha256}}" > "$src/.midlanx-llvm"
    fi
    if [[ "$(cat "$src/.midlanx-sello" 2>/dev/null)" != "$sello" ]]; then
      git -C "$src" checkout -q -- . && git -C "$src" clean -fdq -e .midlanx-llvm
    fi
    for p in libc/patches/llvm/*.patch; do
      if git -C "$src" apply --reverse --check "$PWD/$p" 2>/dev/null; then continue; fi
      git -C "$src" apply "$PWD/$p" || { echo "FALLA: no aplica $p sobre LLVM {{llvm_version}}" >&2; exit 1; }
      echo "==> aplicado $p"
    done
    echo "$sello" > "$src/.midlanx-sello"
    b=build/llvm-libc
    # Las rutas del build no entran en lo compilado (__FILE__ de los asserts, la información de depuración): se
    # reescriben a /midlanx-libc. Sin esto, libc.a y libc++ llevan la ruta del clon (la del home de quien compila)
    # y el SDK cambia según dónde se compile.
    pm="-ffile-prefix-map=$PWD=/midlanx-libc"
    # Un build configurado antes sobre otro fuente (otra copia de LLVM) o sin el prefix map: cmake no deja cambiarle
    # el fuente y no recompila por un cambio de flags en la caché, así que se empieza de nuevo.
    if [[ -f "$b/CMakeCache.txt" ]] && { ! grep -q "^CMAKE_HOME_DIRECTORY:INTERNAL=$PWD/$src/runtimes$" "$b/CMakeCache.txt" \
         || ! grep -qF -- "$pm" "$b/CMakeCache.txt" || ! grep -q '^LLVM_LIBC_INCLUDE_SCUDO:.*=OFF$' "$b/CMakeCache.txt"; }; then
      echo "==> $b estaba configurado sobre otro fuente o con otros flags: se borra y se configura de nuevo"
      rm -rf "$b"
    fi
    if [[ ! -f "$b/build.ninja" ]]; then
      cmake -S "$src/runtimes" -B "$b" -G Ninja \
        -DLLVM_ENABLE_RUNTIMES="libc;compiler-rt" -DLLVM_LIBC_FULL_BUILD=ON \
        -DLLVM_LIBC_INCLUDE_SCUDO=OFF -DCOMPILER_RT_BUILD_SANITIZERS=OFF -DCOMPILER_RT_BUILD_GWP_ASAN=OFF \
        -DCOMPILER_RT_BUILD_XRAY=OFF \
        -DCOMPILER_RT_BUILD_LIBFUZZER=OFF -DCOMPILER_RT_BUILD_PROFILE=OFF \
        -DCOMPILER_RT_BUILD_MEMPROF=OFF -DCOMPILER_RT_BUILD_ORC=OFF -DCOMPILER_RT_BUILD_CTX_PROFILE=OFF \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_C_COMPILER={{cc}} -DCMAKE_CXX_COMPILER={{cxx}} \
        -DCMAKE_C_FLAGS="$pm" -DCMAKE_CXX_FLAGS="$pm" -DCMAKE_ASM_FLAGS="$pm" \
        -DLLVM_USE_LINKER=lld \
        -DCMAKE_INSTALL_PREFIX="{{root}}/build/sysroot"
    fi
    ninja -C "$b" libc
    ninja -C "$b" install-libc
    # compiler-rt builtins: lo que el compilador llama solo (división de 128 bits, etc.; libc++ los
    # usa en <format>). El build de libc ya los configura; acá se compilan y se copian al sysroot.
    ninja -C "$b" clang_rt.builtins-x86_64
    cp "$b/compiler-rt/lib/linux/libclang_rt.builtins-x86_64.a" "{{root}}/build/sysroot/lib/"

# libc++, libc++abi y libunwind de LLVM sobre LLVM libc + la parte C23 (nada de libstdc++ ni
# libgcc_s de GNU). Estáticas: LLVM libc no soporta linking dinámico. Hardening "fast" de libc++.
# Threads: backend externo (libc/include/__external_threading), porque pthread_t de LLVM libc es
# un struct y el backend pthread de libc++ lo trata como escalar.
# Requiere 'just llvm-libc' y los overlays de libc/include (fuente, no hace falta compilar libc/).
[doc("Compila libc++, libc++abi y libunwind sobre la libc de Midland")]
libcxx:
    #!/usr/bin/env bash
    set -euo pipefail
    cd "{{root}}"
    s="$PWD/build/sysroot"
    [[ -f "$s/lib/libc.a" && -f build/llvm-src/runtimes/CMakeLists.txt ]] || { echo "sin LLVM libc — corré 'just llvm-libc'" >&2; exit 1; }
    t=x86_64-unknown-linux-llvm
    # Las rutas del build, reescritas a /midlanx-libc (ver llvm-libc).
    pm="-ffile-prefix-map=$PWD=/midlanx-libc"
    flags="$pm -nostdinc -I$PWD/libc/include -isystem$s/include -idirafter$({{cc}} -print-resource-dir)/include"
    b=build/libcxx
    if [[ -f "$b/CMakeCache.txt" ]] && ! grep -qF -- "$pm" "$b/CMakeCache.txt"; then
      echo "==> $b estaba configurado sin el prefix map: se borra y se configura de nuevo"
      rm -rf "$b"
    fi
    if [[ ! -f "$b/build.ninja" ]]; then
      cmake -S build/llvm-src/runtimes -B "$b" -G Ninja \
        -DLLVM_ENABLE_RUNTIMES="libcxx;libcxxabi;libunwind" \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$s" \
        -DCMAKE_C_COMPILER={{cc}} -DCMAKE_CXX_COMPILER={{cxx}} -DCMAKE_ASM_COMPILER={{cc}} \
        -DCMAKE_C_COMPILER_TARGET=$t -DCMAKE_CXX_COMPILER_TARGET=$t -DCMAKE_ASM_COMPILER_TARGET=$t \
        -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY \
        -DCMAKE_C_FLAGS="$flags" -DCMAKE_CXX_FLAGS="$flags" -DCMAKE_ASM_FLAGS="$flags" \
        -DLIBCXX_ENABLE_SHARED=OFF -DLIBCXXABI_ENABLE_SHARED=OFF -DLIBUNWIND_ENABLE_SHARED=OFF \
        -DLIBCXX_ENABLE_STATIC_ABI_LIBRARY=ON -DLIBCXX_CXX_ABI=libcxxabi \
        -DLIBCXXABI_USE_LLVM_UNWINDER=ON -DLIBCXXABI_ENABLE_STATIC_UNWINDER=ON \
        -DLIBCXX_HAS_EXTERNAL_THREAD_API=ON -DLIBCXXABI_HAS_EXTERNAL_THREAD_API=ON \
        -DLIBCXX_ENABLE_LOCALIZATION=OFF -DLIBCXX_ENABLE_WIDE_CHARACTERS=OFF \
        -DLIBCXX_ENABLE_FILESYSTEM=OFF -DLIBCXX_ENABLE_TIME_ZONE_DATABASE=OFF \
        -DLIBCXX_HARDENING_MODE=fast \
        -DLIBCXX_INCLUDE_TESTS=OFF -DLIBCXXABI_INCLUDE_TESTS=OFF -DLIBUNWIND_INCLUDE_TESTS=OFF \
        -DLIBCXX_INCLUDE_BENCHMARKS=OFF
    fi
    ninja -C "$b" install-unwind install-cxxabi install-cxx

# Cross file de Meson para todo lo que se compila contra la libc de Midland (libc/ y Mesa):
# headers de libc++, overlays de libc/include, LLVM libc y UAPI del kernel; nada del host.
[private]
_cross:
    #!/usr/bin/env bash
    set -euo pipefail
    cd "{{root}}"
    s="$PWD/build/sysroot"
    rd="$({{cc}} -print-resource-dir)/include"
    t=x86_64-unknown-linux-llvm
    mkdir -p build
    cat > build/midland.ini <<EOF
    [binaries]
    c = '{{cc}}'
    cpp = '{{cxx}}'
    c_ld = 'lld'
    cpp_ld = 'lld'
    ar = 'llvm-ar-{{llvm_cc}}'
    strip = 'llvm-strip-{{llvm_cc}}'
    [built-in options]
    c_args = ['--target=$t', '-nostdinc', '-I$PWD/libc/include', '-isystem$s/include', '-idirafter$rd']
    cpp_args = ['--target=$t', '-nostdinc', '-nostdinc++', '-isystem$s/include/c++/v1', '-I$PWD/libc/include', '-isystem$s/include', '-idirafter$rd']
    c_link_args = ['--target=$t']
    cpp_link_args = ['--target=$t']
    [host_machine]
    system = 'linux'
    cpu_family = 'x86_64'
    cpu = 'x86_64'
    endian = 'little'
    EOF

# Compila la parte C23 (libc/, Meson) contra LLVM libc, corre sus tests y verifica que los
# binarios no tocan glibc: estáticos, sin PT_INTERP ni PT_DYNAMIC, sin NEEDED.
# libc/rt (Rust) depende sólo de midland-uapi y de core, con build-std; libc/core es midlanx-core para el enlace.
[doc("Compila la parte C23 (libc/), corre sus tests y verifica que los binarios sean estáticos")]
libc: _cross
    #!/usr/bin/env bash
    set -euo pipefail
    cd "{{root}}"
    s="$PWD/build/sysroot"
    [[ -f "$s/lib/libc.a" ]] || { echo "sin LLVM libc — corré 'just llvm-libc'" >&2; exit 1; }
    b=build/libc
    [[ -f build/llvm-src/libc/CMakeLists.txt ]] || { echo "sin el fuente de LLVM — corré 'just llvm-libc'" >&2; exit 1; }
    [[ -f "$b/build.ninja" ]] || meson setup "$b" libc --cross-file build/midland.ini -Dsysroot="$s" -Dllvm_src="$PWD/build/llvm-src"
    # El fuente del kernel fijado, para tests/uapi_fuente.c (lo que la libc copia y no tiene header UAPI). Sin árbol, el
    # test sale con 77 (SKIP) y lo dice; con árbol, falla si una copia difiere.
    k="{{kernel}}"
    if [[ -f "$k/Makefile" ]]; then meson configure "$b" -Dkernel_src="$(realpath "$k")" >/dev/null
    else echo "AVISO: sin árbol del kernel en $k (MIDLANX_LINUX): uapi_fuente queda SKIP" >&2; meson configure "$b" -Dkernel_src= >/dev/null; fi
    # Meson cuenta un test SKIP (77) como éxito: `meson test` sale 0. Esta receta no: si algún test salió SKIP, termina
    # con 77 después de correrlo todo y de revisar los binarios (regla 5: lo que no pudo correr no es OK), y `just
    # suite` lo muestra como SKIP. Una falla real sigue siendo una falla (salida distinta de 77).
    salida="$b/meson-test.txt"
    meson test -C "$b" --print-errorlogs | tee "$salida"
    fail=0
    for bin in $(find "$b" -maxdepth 1 -type f -executable); do
      if readelf -lW "$bin" | grep -qE 'INTERP|DYNAMIC' || readelf -d "$bin" | grep -q NEEDED; then
        echo "    ✗ $(basename "$bin") no es estático o pide librerías" >&2; fail=1
      else
        echo "    ✓ $(basename "$bin"): estático, sin PT_INTERP, sin NEEDED ($(stat -c %s "$bin") bytes)"
      fi
    done
    (( fail == 0 )) || exit 1
    if skipped=$(grep -E '^ *[0-9]+/[0-9]+ .* SKIP ' "$salida"); then
      echo "SKIP: $(echo "$skipped" | wc -l) test(s) de la libc no pudieron correr en este entorno (no es OK):" >&2
      echo "$skipped" | sed 's/^/    /' >&2
      exit 77
    fi

# El PoC de Mesa del stdio (spec del lock recursivo del FILE, fase 1): ¿radv pierde datos porque exit()
# no vacía los FILE abiertos o porque fflush(NULL) no vacía todos? Core no tiene Mesa: se re-enlaza el
# vk_render.o y el radv ya compilados de un checkout de ui (`ui_build` = su build/, sólo lectura) con la
# libc y el sysroot de ESTE clon, y con la sonda tests/stdio/sonda_stdio.c (--wrap del stdio: qué FILE se
# abren, cuáles quedan abiertos al exit y cuánto les queda en el búfer). Corre vk_render en varias
# configuraciones de Mesa que escriben archivos (cache de shaders en sus tres formas, log a archivo,
# volcado de SPIR-V, u_trace, volcado de shaders) y un control (la sonda deja 100 B en un fopen sin
# fclose: se tiene que ver la pérdida). Con bpftrace (grupo midland-perf), además, los openat de radv.
# Salidas en build/stdio-poc/. Sin GPU visible sale 77 (SKIP).
[doc("PoC: ¿radv pierde datos del stdio al salir? vk_render de ui re-enlazado con la libc de este clon y una sonda")]
stdio-mesa-poc ui_build:
    #!/usr/bin/env bash
    set -euo pipefail
    cd "{{root}}"
    s="$PWD/build/sysroot"; ui="$(realpath "{{ui_build}}")"; m="$ui/mesa-midland"; out="$PWD/build/stdio-poc"
    [[ -f "$m/build.ninja" && -f "$ui/radv-tests/vk_render.o" ]] || { echo "falta $m o $ui/radv-tests/vk_render.o" >&2; exit 1; }
    [[ -f build/libc/libmidland-c.a ]] || { echo "falta la libc: just libc" >&2; exit 1; }
    mkdir -p "$out"
    {{cc}} --target=x86_64-unknown-linux-llvm -std=c23 -O2 -Wall -Wextra -Werror -nostdinc -I"$PWD/libc/include" \
      -isystem"$s/include" -idirafter"$({{cc}} -print-resource-dir)/include" -c tests/stdio/sonda_stdio.c -o "$out/sonda.o"
    read -ra cmd <<< "$(ninja -C "$m" -t commands src/amd/vulkan/libvulkan_radeon.so | tail -1)"
    args=(); skip=0
    for tok in "${cmd[@]:1}"; do
      if (( skip )); then skip=0; continue; fi
      case "$tok" in
        -o|-Wl,--version-script) skip=1 ;;
        -shared|-fPIC|-pthread|-Wl,-Bsymbolic|-Wl,-soname,*|-Wl,--no-undefined) ;;
        */build/libc/libmidlanx-core.a) ;;
        */build/libc/libmidland-c.a) args+=("$PWD/build/libc/libmidland-c.a" "$PWD/build/libc/libmidlanx-core.a") ;;
        */build/sysroot/*) args+=("$s/${tok##*/build/sysroot/}") ;;
        *) args+=("$tok") ;;
      esac
    done
    wraps=(); for f in fopen fdopen open_memstream popen fclose pclose fflush fwrite fputs fputc vfprintf fprintf; do wraps+=("-Wl,--wrap=$f"); done
    bin="$out/vk_render_sonda"
    (cd "$m" && {{cxx}} -o "$bin" "$ui/radv-tests/vk_render.o" "$out/sonda.o" "${wraps[@]}" "${args[@]}")
    readelf -lW "$bin" | grep -qE 'INTERP|DYNAMIC' && { echo "FALLA: el binario es dinámico" >&2; exit 1; }
    echo "==> $bin ($(( $(stat -c %s "$bin") / 1048576 )) MB), con $(realpath build/libc/libmidland-c.a) y $s"
    ref=b50ad02b3c1454645abff07376ea3295b27b2a13f0003f9ac3e74d91c2fa620f
    run() {  # run <nombre> [VAR=valor…]: un directorio nuevo por corrida, con su cache de shaders vacío
      local n="$1"; shift; local d="$out/$n"; rm -rf "$d"; mkdir -p "$d/cache" "$d/spirv"
      local rc=0
      (cd "$d" && env MESA_SHADER_CACHE_DIR="$d/cache" "${@//@D@/$d}" "$bin" "$d/vk_render.png" > "$d/stdout.txt" 2> "$d/stderr.txt") || rc=$?
      if (( rc == 77 )); then echo "SKIP: sin GPU visible"; exit 77; fi
      local png="sin PNG"; [[ -f "$d/vk_render.png" ]] && png=$(sha256sum "$d/vk_render.png" | cut -c1-16)
      [[ "$png" == "${ref:0:16}" ]] && png="$png… (el de referencia)"
      echo "== $n: rc $rc, PNG $png; $*"
      grep '^sonda:' "$d/stderr.txt" | sed 's/^/   /'
      echo "   archivos escritos en $d (tamaño al terminar el proceso):"
      (cd "$d" && find . -type f ! -name "std*.txt" ! -name vk_render.png -printf "%h\n" | sort | uniq -c | awk "NR<=12 {printf \"      %5d archivos en %s\\n\", \$1, \$2}")
      echo "   ($(cd "$d" && find . -type f ! -name 'std*.txt' ! -name vk_render.png | wc -l) archivos)"
      for f in control.txt mesa.log utrace.txt; do [[ -f "$d/$f" ]] && echo "   $f al terminar: $(stat -c %s "$d/$f") B"; done; true
    }
    {
      echo "# stdio-mesa-poc, $(date -Iseconds), core $(git rev-parse --short HEAD), ui_build $ui"
      run defecto
      run cache-db MESA_DISK_CACHE_DATABASE=1
      run cache-foz MESA_DISK_CACHE_SINGLE_FILE=1
      run log MESA_LOG=file MESA_LOG_FILE=@D@/mesa.log MESA_LOG_LEVEL=debug RADV_DEBUG=startup,info
      run spirv MESA_SPIRV_DUMP_PATH=@D@/spirv
      run utrace MESA_GPU_TRACES=print MESA_GPU_TRACEFILE=@D@/utrace.txt
      run shaders RADV_DEBUG=shaders
      run control SONDA_CONTROL=@D@/control.txt
    } | tee "$out/informe.txt"
    {{_medir_fn}}
    echo "== open/openat de radv (bpftrace, configuración por defecto, cache vacío; LLVM libc abre con SYS_open)" | tee -a "$out/informe.txt"
    d="$out/openat"; rm -rf "$d"; mkdir -p "$d/cache"
    prog='tracepoint:syscalls:sys_enter_openat /pid == cpid/ { printf("openat %s flags=0x%x\n", str(args->filename), args->flags); }
      tracepoint:syscalls:sys_enter_open /pid == cpid/ { printf("open %s flags=0x%x\n", str(args->filename), args->flags); }'
    export MESA_SHADER_CACHE_DIR="$d/cache"
    (medir bpftrace -q -c "$bin $d/vk_render.png" -e "$prog" || true) | grep -E '^open' \
      | sed -E "s|$d|<dir>|g; s|[0-9a-f]{38,}|<hash>|g; s|/[0-9a-f]{2}/<hash>|/<xx>/<hash>|; s|part[0-9]+/|part<N>/|; s|/sys/devices/[^ ]*/([a-z_]+) |/sys/devices/<gpu>/\1 |" \
      | sort | uniq -c | sort -rn | tee -a "$out/informe.txt"

# vk_render de un checkout de ui (`ui_build` = su build/, sólo lectura) re-enlazado con la libc y el sysroot
# de ESTE clon, sin sonda: lo que pide CLAUDE.md después de tocar la libc (el PNG de referencia b50ad02b…),
# para core, que no tiene Mesa. 3 corridas en build/vk-render-core/. Sin GPU visible sale 77 (SKIP).
[doc("vk_render de ui re-enlazado con la libc de este clon: el PNG de referencia en 3 corridas")]
vk-render-core ui_build:
    #!/usr/bin/env bash
    set -euo pipefail
    cd "{{root}}"
    s="$PWD/build/sysroot"; ui="$(realpath "{{ui_build}}")"; m="$ui/mesa-midland"; out="$PWD/build/vk-render-core"
    [[ -f "$m/build.ninja" && -f "$ui/radv-tests/vk_render.o" ]] || { echo "falta $m o $ui/radv-tests/vk_render.o" >&2; exit 1; }
    mkdir -p "$out"
    read -ra cmd <<< "$(ninja -C "$m" -t commands src/amd/vulkan/libvulkan_radeon.so | tail -1)"
    args=(); skip=0
    for tok in "${cmd[@]:1}"; do
      if (( skip )); then skip=0; continue; fi
      case "$tok" in
        -o|-Wl,--version-script) skip=1 ;;
        -shared|-fPIC|-pthread|-Wl,-Bsymbolic|-Wl,-soname,*|-Wl,--no-undefined) ;;
        */build/libc/libmidlanx-core.a) ;;
        */build/libc/libmidland-c.a) args+=("$PWD/build/libc/libmidland-c.a" "$PWD/build/libc/libmidlanx-core.a") ;;
        */build/sysroot/*) args+=("$s/${tok##*/build/sysroot/}") ;;
        *) args+=("$tok") ;;
      esac
    done
    bin="$out/vk_render"
    (cd "$m" && {{cxx}} -o "$bin" "$ui/radv-tests/vk_render.o" "${args[@]}")
    readelf -lW "$bin" | grep -qE 'INTERP|DYNAMIC' && { echo "FALLA: el binario es dinámico" >&2; exit 1; }
    echo "==> $bin, con $PWD/build/libc/libmidland-c.a y $s/lib/libc.a ($(sha256sum "$s/lib/libc.a" | cut -c1-16)…)"
    ref=b50ad02b3c1454645abff07376ea3295b27b2a13f0003f9ac3e74d91c2fa620f
    for i in 1 2 3; do
      rm -rf "$out/$i"; mkdir -p "$out/$i/cache"
      rc=0; MESA_SHADER_CACHE_DIR="$out/$i/cache" "$bin" "$out/$i/vk_render.png" > "$out/$i/salida.txt" 2>&1 || rc=$?
      if (( rc == 77 )); then echo "SKIP: sin GPU visible"; exit 77; fi
      sha=$(sha256sum "$out/$i/vk_render.png" 2>/dev/null | cut -d' ' -f1 || true)
      echo "corrida $i: rc $rc, $(grep -o 'píxeles verificados: [0-9/]*' "$out/$i/salida.txt" || echo 'sin verificación'), PNG ${sha:-ninguno}"
      [[ $rc == 0 && "$sha" == "$ref" ]] || { echo "FALLA: corrida $i" >&2; exit 1; }
    done
    echo "vk-render-core: OK (el PNG de referencia en 3 de 3)"

# ─────────────────────────────────────────────────────────────
# El SDK: lo que se publica para compilar contra la libc de Midland, sin clonar este repo ni compilar LLVM. Sólo
# Meson (William, 2026-12-20: "cmake esta prohibido en midland"): un cross file, nada de toolchain files de CMake.
# ─────────────────────────────────────────────────────────────

# Arma build/sdk/midlanx-sdk-<VERSION>-x86_64-linux/ y su tarball (.tar.zst) con SHA256SUMS, desde lo compilado:
#   sysroot/      include (LLVM libc, libc++, los headers del kernel) y lib (crt, libc.a, libm.a, libc++,
#                 libc++abi, libunwind, los builtins de compiler-rt, libmidland-c.a y libmidlanx-core.a)
#   overlays/     los headers de libc/include, que van antes que sysroot/include
#   share/meson/  el cross file, con rutas relativas a sí mismo (@DIRNAME@): el SDK se extrae donde sea; y con-rust.ini
#   share/just/   isla.just, el contrato de la isla (check-isla)
#   licenses/     las de LLVM, la del kernel (los headers de la UAPI, con la Linux-syscall-note; la copia de LICENSES/)
#                 y la de Midland
# Reproducible: el orden, los dueños y las fechas del tarball salen del commit (SOURCE_DATE_EPOCH).
[doc("Arma el SDK (sysroot, overlays, cross file de Meson, check-isla) y su tarball con SHA256SUMS")]
sdk:
    #!/usr/bin/env bash
    set -euo pipefail
    cd "{{root}}"
    s=build/sysroot; mc=build/libc/libmidland-c.a; core=build/libc/libmidlanx-core.a; src=build/llvm-src
    for f in "$s/lib/libc.a" "$s/lib/libc++.a" "$s/include/linux/futex.h" "$mc" "$core" "$src/libc/LICENSE.TXT"; do
      [[ -f "$f" ]] || { echo "FALLA: falta $f: corré 'just setup'" >&2; exit 1; }
    done
    v=$(tr -d '[:space:]' < VERSION)
    nombre="midlanx-sdk-$v-x86_64-linux"
    out=build/sdk; d="$out/$nombre"
    rm -rf -- "${d:?}"; mkdir -p "$d/sysroot/lib" "$d/share/meson" "$d/share/just" "$d/licenses"
    cp -a "$s/include" "$d/sysroot/"
    [[ ! -d "$s/share" ]] || cp -a "$s/share" "$d/sysroot/"
    cp -a "$s"/lib/*.o "$s"/lib/*.a "$d/sysroot/lib/"
    [[ ! -f "$s/lib/libc++.modules.json" ]] || cp -a "$s/lib/libc++.modules.json" "$d/sysroot/lib/"
    # Meson arma libmidland-c.a como thin archive (guarda las rutas de los objetos en build/libc, no los objetos):
    # copiado, no enlaza. Se rehace como archive normal, con los objetos adentro (L: los miembros de otro archive).
    llvm-ar-{{llvm_cc}} qcsL "$d/sysroot/lib/libmidland-c.a" "$mc"
    cp -a "$core" "$d/sysroot/lib/"
    # Ninguna ruta del build adentro: el SDK no puede depender de dónde se compiló ni publicar el home de nadie.
    if rutas=$(grep -rlaF -e "$PWD" -e "$HOME/" -- "$d"); then
      echo "FALLA: el SDK lleva rutas de esta máquina ($PWD o $HOME) en:" >&2; echo "$rutas" | sed 's/^/    /' >&2; exit 1
    fi
    for a in "$d"/sysroot/lib/*.a; do
      [[ "$(head -c 8 "$a")" == '!<arch>' ]] || { echo "FALLA: $a no es un archive normal (¿thin?): no enlazaría fuera de este build" >&2; exit 1; }
    done
    cp -a libc/include "$d/overlays"
    cp -a isla.just "$d/share/just/"
    cp -a LICENSE "$d/licenses/midlanx-MPL-2.0.txt"
    for c in libc compiler-rt libcxx libcxxabi libunwind; do cp -a "$src/$c/LICENSE.TXT" "$d/licenses/llvm-$c.txt"; done
    cp -a LICENSES/linux-*.txt "$d/licenses/"
    # msun (FreeBSD) no trae una licencia para todo: el aviso de cada archivo, que sus términos piden conservar.
    find libc/src/math/ld80/freebsd -type f | sort | while read -r f; do
      aviso=$(awk '/^\/\*/{b=""; in_c=1} in_c{b=b $0 "\n"} /\*\//{if (in_c && b ~ /Copyright/) {printf "%s", b; exit} in_c=0}' "$f")
      [[ -n "$aviso" ]] || { echo "FALLA: $f no tiene aviso de copyright" >&2; exit 1; }
      printf '==== %s\n%s\n\n' "${f#libc/src/math/ld80/}" "$aviso"
    done > "$d/licenses/freebsd-msun.txt"
    kver=$(awk '/LINUX_VERSION_(MAJOR|PATCHLEVEL|SUBLEVEL) /{v = v (v == "" ? "" : ".") $3} END {print v}' "$s/include/linux/version.h")
    [[ "$kver" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "FALLA: no se pudo leer la versión del kernel de los headers ('$kver')" >&2; exit 1; }
    commit=$(git rev-parse --short=12 HEAD)
    t=x86_64-unknown-linux-llvm
    L="sdk / 'sysroot' / 'lib'"
    crt0="$L / 'crt1.o', $L / 'crti.o'"
    fin="$L / 'libc.a', $L / 'libm.a', $L / 'libclang_rt.builtins-x86_64.a', $L / 'crtn.o'"
    cat > "$d/share/meson/midlanx-x86_64.ini" <<EOF
    # midlanx-sdk $v ($commit): el cross file de Meson para compilar contra la libc de Midland.
    #
    #   meson setup build --cross-file <sdk>/share/meson/midlanx-x86_64.ini
    #
    # Todo sale estático, sin glibc y sin nada del host más que el compilador: clang/lld/llvm $(echo {{llvm_cc}}) (los binarios
    # con la versión en el nombre; si no están, Meson falla). Sólo ejecutables estáticos: LLVM libc no soporta
    # linking dinámico, así que shared_library() no sirve. Las rutas son relativas a este archivo (@DIRNAME@).
    # El orden de enlace es el contrato de la isla: libmidland-c.a antes que libc++/libc++abi y que libc.a.
    # libmidlanx-core.a son los hilos y el malloc. Un programa con Rust de Midland trae su propia midlanx-core (con la
    # feature c-abi) y no puede llevar dos: suma --cross-file <sdk>/share/meson/con-rust.ini, que la saca.

    [constants]
    sdk = '@DIRNAME@' / '..' / '..'
    t = '--target=$t'
    midlanx_core = [$L / 'libmidlanx-core.a']

    [binaries]
    c = 'clang-{{llvm_cc}}'
    cpp = 'clang++-{{llvm_cc}}'
    c_ld = 'lld'
    cpp_ld = 'lld'
    ar = 'llvm-ar-{{llvm_cc}}'
    strip = 'llvm-strip-{{llvm_cc}}'

    [built-in options]
    c_args = [t, '-nostdlibinc', '-I' + sdk / 'overlays', '-isystem' + sdk / 'sysroot' / 'include']
    cpp_args = [t, '-nostdlibinc', '-nostdinc++', '-isystem' + sdk / 'sysroot' / 'include' / 'c++' / 'v1', '-I' + sdk / 'overlays', '-isystem' + sdk / 'sysroot' / 'include']
    c_link_args = [t, '-static', '-nostdlib', $crt0, $L / 'libmidland-c.a'] + midlanx_core + [$fin]
    cpp_link_args = [t, '-static', '-nostdlib', $crt0, $L / 'libmidland-c.a'] + midlanx_core + [$L / 'libc++.a', $L / 'libc++abi.a', $L / 'libunwind.a', $fin]

    [host_machine]
    system = 'linux'
    cpu_family = 'x86_64'
    cpu = 'x86_64'
    endian = 'little'
    EOF
    cat > "$d/share/meson/con-rust.ini" <<EOF
    # Para un programa con Rust de Midland, después de midlanx-x86_64.ini: la midlanx-core es la que trae ese Rust, con
    # la feature c-abi. Con la del SDK además, el enlace falla (duplicate symbol: midlanx_core_heap).
    [constants]
    midlanx_core = []
    EOF
    cat > "$d/README.md" <<EOF
    # midlanx-sdk $v

    La libc de Midland para compilar con Meson: LLVM libc {{llvm_version}}, libmidland-c, midlanx-core y libc++,
    estática y sin glibc. De [midlanx/libc](https://github.com/midlanx/libc) en \`$commit\`.

    \`\`\`bash
    meson setup build --cross-file <este directorio>/share/meson/midlanx-x86_64.ini
    meson compile -C build
    just --justfile <este directorio>/share/just/isla.just check-isla build/<binario>   # el contrato de la isla
    \`\`\`

    - Pide clang, lld y llvm {{llvm_cc}} con la versión en el nombre (\`clang-{{llvm_cc}}\`, \`llvm-ar-{{llvm_cc}}\`…), como los instalan
      Fedora y apt.llvm.org. Nada más del host.
    - Sólo ejecutables estáticos: LLVM libc no soporta linking dinámico.
    - Sólo Meson. CMake no tiene soporte en Midland.
    - Los hilos y el malloc son los de midlanx-core (\`libmidlanx-core.a\`), uno solo por programa. Si el programa ya trae
      midlanx-core porque tiene Rust de Midland, sumá \`--cross-file <este directorio>/share/meson/con-rust.ini\`.
    - Los headers de la UAPI son los de Linux $kver, del release {{uapi_version}} de midlanx/core-generator.
    - Licencias en \`licenses/\`: LLVM (Apache-2.0 con la excepción de LLVM), los headers del kernel (GPL-2.0 con la
      Linux-syscall-note) y Midland (MPL-2.0).
    EOF
    export SOURCE_DATE_EPOCH=$(git log -1 --format=%ct)
    tar --sort=name --owner=0 --group=0 --numeric-owner --mtime="@$SOURCE_DATE_EPOCH" -C "$out" -cf - "$nombre" \
      | zstd -q -19 -T0 -o "$out/$nombre.tar.zst" -f
    (cd "$out" && sha256sum "$nombre.tar.zst" > SHA256SUMS)
    echo "==> $out/$nombre.tar.zst ($(du -h "$out/$nombre.tar.zst" | cut -f1)): $(cut -c1-16 "$out/SHA256SUMS")…"

# Swift (el toolchain, el runtime, el puente Swift–Rust, swift-exec y sus pruebas) vive en su propio repo desde el
# 2026-12-02. check-isla, arriba, sigue acá: es el contrato de la isla de la libc, y lo que se enlaza con ella lo
# llama con `just --justfile <libc>/justfile check-isla <binario>`.

# La suite de midlanx-libc: la libc y sus datos por hilo y las reglas duras. Lo que no puede correr en el entorno
# sale SKIP (77), nunca OK.
[doc("La suite de midlanx-libc: libc y check (build/suite.txt)")]
suite:
    #!/usr/bin/env bash
    set -uo pipefail
    cd "{{ root }}"
    export PATH="$HOME/.cargo/bin:$PATH"
    mkdir -p build
    exec > >(tee build/suite.txt) 2>&1
    resumen=(); fallas=0
    paso() {
      local n=$1 rc=0; shift
      echo; echo "######## $n"
      "$@" || rc=$?
      echo "######## $n: rc=$rc"
      if (( rc == 0 )); then resumen+=("OK     $n")
      elif (( rc == 77 )); then resumen+=("SKIP   $n")
      else resumen+=("FALLA  $n (rc $rc)"); fallas=$((fallas + 1)); fi
    }
    echo "# just suite (midlanx/libc), $(date -Is), HEAD $(git rev-parse --short HEAD), $(whoami)"
    paso "just libc" just libc
    for n in 1 2 3 4 5 6 7 8; do paso "tsd $n" timeout 30 build/libc/tsd "$n"; done
    paso "just check" just check
    echo; echo "######## resumen"
    printf '%s\n' "${resumen[@]}"
    echo "######## $fallas fallas · salida entera en build/suite.txt"
    (( fallas == 0 ))

# ─────────────────────────────────────────────────────────────
# Lo común a los repos de midlanx: las reglas duras y el toolchain igual al de core-generator.
# ─────────────────────────────────────────────────────────────

# Corre todas las verificaciones de reglas duras, y que el toolchain y el target sean los de core-generator.
check: check-no-libc check-no-gnu-target check-igual-al-generador check-uapi
    @echo "==> reglas duras OK"

# Los headers en C y el crate midland-uapi salen del mismo kernel sólo si son del mismo release: con versiones distintas,
# C y Rust verían una UAPI distinta sin que nada lo diga.
[doc("Que el crate midland-uapi de cada Cargo.lock sea del mismo release que los headers de la UAPI")]
check-uapi:
    #!/usr/bin/env bash
    set -euo pipefail
    cd "{{root}}"
    fail=0; n=0
    for l in $(git ls-files -- '*Cargo.lock'); do
      v=$(awk '/^name = "midland-uapi"$/{getline; gsub(/"/, "", $3); print $3}' "$l")
      [[ -n "$v" ]] || continue
      n=$((n + 1))
      if [[ "$v" == "{{uapi_version}}" ]]; then echo "    $l: midland-uapi $v, igual que los headers"
      else echo "FALLA: $l tiene midland-uapi '$v' y los headers son de {{uapi_version}}" >&2; fail=1; fi
    done
    (( n > 0 )) || { echo "FALLA: ningún Cargo.lock tiene midland-uapi: no se comparó nada" >&2; exit 1; }
    exit $fail

# rust-toolchain.toml y el target propio (targets/x86_64-unknown-linux-midland.json) son copias en cada repo: un
# enlace a otro repo se rompe en silencio (el PoC de estructura vio a rustup caer a stable sin avisar). La fuente es
# midlanx/core-generator; esto falla si la copia de este repo es distinta, o si no hay un clon de core-generator al
# lado para comparar.
[doc("Que rust-toolchain.toml y el target propio sean iguales a los de core-generator")]
check-igual-al-generador:
    #!/usr/bin/env bash
    set -euo pipefail
    cd "{{root}}"
    u="{{generador}}"
    [[ -f "$u/rust-toolchain.toml" ]] || { echo "FALLA: no hay un clon de core-generator en $u: no se pudo comparar el toolchain" >&2; exit 1; }
    fail=0
    for par in "rust-toolchain.toml rust-toolchain.toml" \
               "targets/x86_64-unknown-linux-midland.json uapi/targets/x86_64-unknown-linux-midland.json"; do
      set -- $par
      if cmp -s "$1" "$u/$2"; then echo "    $1: igual a core-generator/$2"
      else echo "FALLA: $1 no es igual a core-generator/$2" >&2; diff "$u/$2" "$1" >&2 || true; fail=1; fi
    done
    exit $fail

# Regla 1 — ninguna dependencia puede arrastrar libc, ni transitivamente.
check-no-libc:
    #!/usr/bin/env bash
    set -euo pipefail
    cd "{{root}}"
    # Cada workspace de Cargo del repo (trackeado o no, sin build/), por su raíz real
    # (cargo locate-project). Antes miraba sólo un Cargo.toml en la raíz, que no existe, y
    # salía "skip" sin auditar nada: un falso OK (regla 5).
    mapfile -t manifests < <(git ls-files -co --exclude-standard -- '*Cargo.toml' | grep -v '^build/' || true)
    if (( ${#manifests[@]} == 0 )); then echo "SKIP: no hay ningún Cargo.toml en el repo; nada que auditar"; exit 0; fi
    export PATH="$HOME/.cargo/bin:$PATH"
    command -v cargo >/dev/null || { echo "FALLA: hay ${#manifests[@]} Cargo.toml y cargo no está: no se pudo auditar" >&2; exit 1; }
    declare -A roots=()
    for m in "${manifests[@]}"; do
      r=$(cd "$(dirname "$m")" && cargo locate-project --workspace --message-format plain 2>&1) \
        || { echo "FALLA: cargo locate-project en $m: $r" >&2; exit 1; }
      roots["$(dirname "$r")"]=1
    done
    banned='^(libc|glibc|musl|relibc)$'
    # Herramientas del host: corren en la máquina que compila, como clang, y su salida es código
    # fuente, no un binario de Midland. Pueden compilar para el target -gnu del host (CLAUDE.md: "El
    # host compila; el resultado no usa nada del host"). Cada una, con su porqué. El check la
    # imprime en cada corrida y verifica que ningún workspace de Midland dependa de ella.
    # Hoy ninguna en este repo.
    declare -A host_tools=()
    fails=0
    declare -A trees=()
    for w in $(printf '%s\n' "${!roots[@]}" | sort); do
      rel=${w#"$PWD"/}
      # El target con el que compila: build.target de su .cargo/config.toml, o el host de rustc.
      # "is not set" = sin build.target (usa el host); cualquier otro error, falla.
      rc=0; cfg=$(cd "$w" && RUSTC_BOOTSTRAP=1 cargo config get build.target --format json-value \
                  -Z unstable-options 2>&1) || rc=$?
      if (( rc == 0 )); then tgt=$(echo "$cfg" | tr -d '"')
      elif [[ "$cfg" == *"is not set"* ]]; then tgt=$(rustc -vV | sed -n 's/^host: //p')
      else echo "FALLA: no se pudo leer build.target de $rel: $cfg" >&2; exit 1; fi
      echo "==> $rel (target: $(basename "$tgt" .json))"
      before=$fails
      # Si cargo falla, el check FALLA: un chequeo que no corre no aprueba. Con --locked: el Cargo.lock commiteado
      # es el que se audita.
      if ! tree=$(cd "$w" && RUSTC_BOOTSTRAP=1 cargo tree --locked --workspace -e normal,build --prefix none 2>&1); then
        echo "FALLA: cargo tree no pudo correr en $rel; no se pudo auditar:" >&2; echo "$tree" | sed 's/^/    /' >&2
        fails=$((fails + 1)); continue
      fi
      trees["$rel"]="$tree"
      hits=$(echo "$tree" | awk '{print $1}' | sort -u | grep -E "$banned" || true)
      if [[ -n "$hits" && -n "${host_tools[$rel]:-}" ]]; then
        echo "    excepción de herramienta del host: $rel arrastra $(echo $hits) del host, y no entra en ningún binario de Midland"
      elif [[ -n "$hits" ]]; then
        echo "FALLA: $rel arrastra $(echo $hits):" >&2
        for c in $hits; do (cd "$w" && RUSTC_BOOTSTRAP=1 cargo tree --offline --workspace -i "$c" -e normal,build 2>&1 | sed 's/^/    /' || true) >&2; done
        fails=$((fails + 1))
      fi
      pat="-linux-"; pat+="gnu"
      if [[ "$tgt" == *"$pat"* ]]; then
        if [[ -n "${host_tools[$rel]:-}" ]]; then
          echo "    excepción de herramienta del host: $rel, target $(basename "$tgt"), no entra en ningún binario de Midland (${host_tools[$rel]})"
        else
          echo "FALLA: $rel compila para $tgt (la std de Rust sobre el glibc del host)" >&2
          fails=$((fails + 1))
        fi
      fi
      (( fails > before )) || echo "    limpio: $(echo "$tree" | awk 'NF{print $1}' | sort -u | wc -l) crates"
    done
    # El agujero que deja la excepción: que algún workspace de Midland enlace un crate de una
    # herramienta del host. Sus paquetes no pueden aparecer en ningún otro árbol.
    for t in "${!host_tools[@]}"; do
      # Una herramienta que no es archivo de este repo se audita en el suyo.
      if [[ -z "$(git ls-files -- "$t/Cargo.toml")" ]]; then
        echo "    $t: herramienta del host de otro repo, no de este (se audita allá)"; continue
      fi
      [[ -n "${trees[$t]:-}" ]] || { echo "FALLA: la herramienta del host $t no está entre los workspaces auditados" >&2; fails=$((fails + 1)); continue; }
      pkgs=$(cd "$t" && cargo metadata --offline --locked --no-deps --format-version 1 \
             | python3 -c 'import json,sys; print(" ".join(p["name"] for p in json.load(sys.stdin)["packages"]))')
      for w in "${!trees[@]}"; do
        [[ "$w" == "$t" ]] && continue
        for p in $pkgs; do
          if echo "${trees[$w]}" | awk '{print $1}' | grep -qx "$p"; then
            echo "FALLA: $w depende de $p, de la herramienta del host $t" >&2; fails=$((fails + 1))
          fi
        done
      done
      echo "==> $t ($pkgs): ningún otro workspace de este repo depende de él"
    done
    (( fails == 0 )) || { echo "FALLA: $fails problema(s) en los workspaces de Cargo" >&2; exit 1; }

# Regla 2 — nada de -gnu en los targets.
check-no-gnu-target:
    #!/usr/bin/env bash
    set -euo pipefail
    echo "==> buscando targets -gnu"
    cd "{{root}}"
    # git ls-files: solo archivos del proyecto (respeta .gitignore y NO entra en
    # submódulos, así el kernel en linux/ queda afuera). Si git falla, falla el check.
    files=$(git ls-files -co --exclude-standard -- \
              '*.toml' '*.json' 'justfile' '*/justfile' '*.yml' '*.yaml' '*.build')
    # El patrón se arma en dos partes para que esta receta no se encuentre a sí misma.
    pat="-linux-"; pat+="gnu"
    hits=""
    if [[ -n "$files" ]]; then
      mapfile -t list <<< "$files"
      # grep: 0 = hay match, 1 = limpio, 2 = no pudo leer algo. Un archivo
      # ilegible NO es un archivo limpio: si no se pudo auditar, falla.
      rc=0; hits=$(grep -Hn -e "$pat" -- "${list[@]}") || rc=$?
      if (( rc == 2 )); then
        echo "FALLA: no se pudieron leer todos los archivos; no se pudo auditar." >&2; exit 1
      fi
    fi
    if [[ -n "$hits" ]]; then
      echo "FALLA: aparece un target -gnu:" >&2; echo "$hits" >&2; exit 1
    fi
    echo "    limpio"

# Instala los git hooks que hacen cumplir las reglas duras.
install-hooks:
    #!/usr/bin/env bash
    set -euo pipefail
    hook="{{root}}/.git/hooks/pre-commit"
    printf '#!/usr/bin/env bash\nexec just check\n' > "$hook"
    chmod +x "$hook"
    echo "==> instalado $hook"

# Medir (plan del PoC, "Cómo se mide": Systems Performance, de Brendan Gregg). perf y bpftrace son las
# copias con capacidades de /usr/local/libexec/midland-perf/ (grupo midland-perf; las arma
# /usr/local/sbin/midland-perf-setup): miden el kernel y el espacio de usuario sin bajar
# perf_event_paranoid. Sin ellas, cada receta sale SKIP (77) con el motivo. Herramientas del host: no
# entran en ningún binario de Midland.
# ─────────────────────────────────────────────────────────────

perf_dir := "/usr/local/libexec/midland-perf"

# El entorno antes de medir (benchmarking activo, cap. 12): el gobernador y la preferencia de energía de la
# CPU, el SMT, la carga y las herramientas. Informa; avisa lo que vuelve ruidosa una medición.
[doc("El entorno antes de medir: gobernador de CPU, carga, SMT y las herramientas de medición")]
medir-entorno:
    #!/usr/bin/env bash
    set -uo pipefail
    c=/sys/devices/system/cpu
    gov=$(cat $c/cpu0/cpufreq/scaling_governor 2>/dev/null || echo "?")
    epp=$(cat $c/cpu0/cpufreq/energy_performance_preference 2>/dev/null || echo "?")
    echo "CPU: $(nproc) hilos, SMT $(cat $c/smt/active 2>/dev/null || echo ?), gobernador $gov, preferencia de energía $epp"
    echo "frecuencia: $(cat $c/cpu0/cpufreq/scaling_min_freq) a $(cat $c/cpu0/cpufreq/scaling_max_freq) kHz (cpu0)"
    echo "carga: $(cut -d' ' -f1-3 /proc/loadavg)"
    echo "kernel: $(uname -r), perf_event_paranoid $(cat /proc/sys/kernel/perf_event_paranoid)"
    if ! getent group midland-perf | grep -qw "$(id -un)"; then
      echo "perf y bpftrace: $(id -un) no está en el grupo midland-perf (sudo /usr/local/sbin/midland-perf-setup)"
    else
      # El directorio es sólo del grupo: se mira con el grupo activo (sg, si esta sesión arrancó antes).
      g() { if id -Gn | grep -qw midland-perf; then bash -c "$1"; else sg midland-perf -c "$1"; fi; }  # (sin `medir`: sólo prueba)
      for t in perf bpftrace; do
        g "test -x {{perf_dir}}/$t" && echo "$t: {{perf_dir}}/$t ($(g "getcap {{perf_dir}}/$t" | cut -d' ' -f2-))" \
          || echo "$t: falta en {{perf_dir}} (sudo /usr/local/sbin/midland-perf-setup)"
      done
    fi
    [[ "$gov" == performance ]] || echo "AVISO: el gobernador es '$gov': la frecuencia cambia con la carga y mueve los números entre corridas. Para medir fino: sudo cpupower frequency-set -g performance (y volver a powersave al terminar)."
    awk '{exit !($1 >= 1.0)}' /proc/loadavg && echo "AVISO: la carga es >= 1: otra cosa está corriendo."
    true

# `medir <perf|bpftrace> <args…>`: corre la copia con capacidades, directo si el grupo midland-perf está activo en
# esta sesión y si no con sg (no pide contraseña a un miembro). Sin el grupo, SKIP (77).
_medir_fn := '''
medir() {
  local t="/usr/local/libexec/midland-perf/$1"; shift  # = perf_dir (just no interpola dentro de una variable)
  if ! getent group midland-perf | grep -qw "$(id -un)"; then
    echo "SKIP: $(id -un) no está en el grupo midland-perf (sudo /usr/local/sbin/midland-perf-setup)"; exit 77
  fi
  if id -Gn | grep -qw midland-perf; then "$t" "$@"; else sg midland-perf -c "$(printf '%q ' "$t" "$@")"; fi
}
'''

# Los contadores de hardware de un comando, del espacio de usuario (:u) y del kernel (:k), con MEDIR_CORRIDAS
# corridas (5 por defecto: media y dispersión), cap. 6. El procesador cuenta pocos eventos a la vez: con más, los
# reparte por turnos (el % entre paréntesis). MEDIR_EVENTOS elige otros (de a 4 a 6 para que no se repartan).
[doc("perf stat de un comando: ciclos, instrucciones, caché y saltos, del usuario y del kernel")]
perf-stat +cmd:
    #!/usr/bin/env bash
    set -euo pipefail
    {{_medir_fn}}
    ev="${MEDIR_EVENTOS:-task-clock,context-switches,cpu-migrations,page-faults,cycles:u,cycles:k,instructions:u,instructions:k,cache-references,cache-misses,branches,branch-misses}"
    medir perf stat -r "${MEDIR_CORRIDAS:-5}" -e "$ev" -- {{cmd}}

# Dónde se va el tiempo de un comando: perf record con la pila (dwarf: los binarios estáticos de Midland no
# garantizan frame pointers) y el reporte en texto; si está la plantilla de d3-flame-graph, también el flame
# graph en HTML. Queda en build/perf/<nombre>.
[doc("perf record de un comando: el reporte de dónde se va el tiempo (y el flame graph si hay plantilla)")]
perf-record nombre +cmd:
    #!/usr/bin/env bash
    set -euo pipefail
    {{_medir_fn}}
    cd "{{root}}"
    out="$PWD/build/perf/{{nombre}}"; mkdir -p "$out"
    rc=0; medir perf record -F 999 -g --call-graph dwarf,16384 -o "$out/perf.data" -- {{cmd}} > "$out/salida.txt" 2>&1 || rc=$?
    (( rc == 77 )) && { tail -1 "$out/salida.txt"; exit 77; }
    (( rc == 0 )) || { tail -5 "$out/salida.txt" >&2; exit $rc; }
    medir perf report -i "$out/perf.data" --stdio --no-children --percent-limit 1 > "$out/reporte.txt" 2>/dev/null
    echo "==> $out/reporte.txt (las funciones con >= 1 % de las muestras):"
    grep -E '^ +[0-9]+\.[0-9]+%' "$out/reporte.txt" | head -25
    if [[ -f /usr/share/d3-flame-graph/d3-flamegraph-base.html ]]; then
      (cd "$out" && medir perf script -i "$out/perf.data" report flamegraph -o "$out/flamegraph.html" >/dev/null 2>&1) \
        && echo "==> flame graph: $out/flamegraph.html"
    else
      echo "(sin flame graph en HTML: falta la plantilla, sudo dnf install js-d3-flame-graph)"
    fi

# Las syscalls de un comando: cuántas y cuánto tardan (total y promedio, por número de syscall). Con bpftrace,
# que corre el comando (-c): perf trace pide BPF y tracefs, que la copia de perf no tiene a propósito. Los
# números de syscall están en linux/arch/x86/entry/syscalls/syscall_64.tbl.
[doc("Las syscalls de un comando: cantidad y latencia total y promedio (bpftrace)")]
perf-syscalls +cmd:
    #!/usr/bin/env bash
    set -euo pipefail
    {{_medir_fn}}
    prog='tracepoint:raw_syscalls:sys_enter /pid == cpid/ { @t[tid] = nsecs; }
      tracepoint:raw_syscalls:sys_exit /pid == cpid && @t[tid]/ { $d = nsecs - @t[tid];
        @cantidad[args->id] = count(); @ns_total[args->id] = sum($d); @ns_promedio[args->id] = avg($d); delete(@t[tid]); }
      END { clear(@t); }'
    medir bpftrace -q -c {{quote(cmd)}} -e "$prog" | grep -E '^@|^$'

# La latencia de las syscalls de un proceso que ya corre, por nombre, en histogramas (cap. 15), durante
# `segundos`.
[doc("bpftrace: histogramas de latencia de cada syscall de un proceso por nombre")]
bpf-syscalls proceso segundos="10":
    #!/usr/bin/env bash
    set -euo pipefail
    {{_medir_fn}}
    prog='tracepoint:raw_syscalls:sys_enter /comm == "{{proceso}}"/ { @t[tid] = nsecs; }
      tracepoint:raw_syscalls:sys_exit /@t[tid]/ { @ns[args->id] = hist(nsecs - @t[tid]); delete(@t[tid]); }
      interval:s:{{segundos}} { exit(); } END { clear(@t); }'
    medir bpftrace -q -e "$prog"
