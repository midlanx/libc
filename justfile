# midland2/core/libc — command runner (https://github.com/casey/just)
#
#   just              lista las recetas
#
# midland-libc: LLVM libc 22.1.8 en full build con Scudo, la parte C23 (libc/) y la isla en Rust (libc/rt), y libc++
# sobre ella. Lo compilado de acá (build/sysroot y build/libc/libmidland-c.a) lo toman los demás repos (core/kernel,
# core/alloc, core/rt, core/swift, los frameworks) por la ruta del árbol. Swift (el runtime y swift-exec) vive en
# core/swift desde el 2026-12-02.
#
# Desde un clon limpio en el árbol, en orden: just llvm-libc-fetch · llvm-libc · libcxx · libc (o `just setup`).
# Los headers del kernel salen del kernel fijado de core/uapi (su submódulo linux: `just kernel` allá).
#
# Este repo vive en el árbol de Midland, ~/midland2, con las mismas rutas que el grupo midland2 de GitLab
# (core/{uapi,kernel,alloc,rt,libc}, frameworks/…, platform/…, apps/…). Lo de los otros repos se toma por Cargo
# (git a GitLab, y en local el [patch] de ~/midland2/.cargo/config.toml a la carpeta) o, si es compilado
# (el sysroot de core/libc, radv de video), por la ruta del árbol: `arbol` abajo. Nada de submódulos de otros
# repos de midland2.
#
# Regla: acá no hay scripts .sh sueltos. Todo comando del proyecto vive en un justfile.

set shell := ["bash", "-uc"]

root  := justfile_directory()
# La raíz del árbol ~/midland2 (este repo está en <árbol>/core/libc).
arbol := root / ".." / ".."

[private]
default:
    @just --list --unsorted

# El kernel fijado vive en core/uapi (su submódulo linux): de ahí salen los headers de la UAPI del sysroot.
kernel := arbol / "core" / "uapi" / "linux"

# ─────────────────────────────────────────────────────────────
# Puesta en marcha. Rust y los paquetes del sistema: `just deps` y `just rust-install` en core/uapi.
# ─────────────────────────────────────────────────────────────

[doc("Trae el submódulo de este repo: LLVM (sparse). El kernel es de core/uapi ('just kernel' allá)")]
fetch: llvm-libc-fetch
    #!/usr/bin/env bash
    set -euo pipefail
    [[ -f "{{kernel}}/Makefile" ]] || echo "AVISO: falta el kernel fijado en {{kernel}}: corré 'just kernel' en core/uapi (lo pide 'just llvm-libc')" >&2

[doc("Desde cero: LLVM (sparse), LLVM libc, libc++ y nuestra libc")]
setup: fetch llvm-libc libcxx libc

# ─────────────────────────────────────────────────────────────
# La libc: LLVM libc (full build, Scudo) + la parte C23 + la isla en Rust, y libc++ sobre ella.
# ─────────────────────────────────────────────────────────────

# Trae llvm-project shallow y sparse (~100 MB en vez de varios GB).
llvm-libc-fetch:
    #!/usr/bin/env bash
    set -euo pipefail
    cd "{{root}}"
    if [[ ! -f llvm-project/libc/CMakeLists.txt ]]; then
      git submodule init llvm-project
      git submodule update --init --checkout --depth 1 --filter=blob:none llvm-project
    fi
    git -C llvm-project sparse-checkout set libc runtimes cmake llvm/cmake llvm/utils/lit llvm/utils/llvm-lit \
      third-party compiler-rt libcxx libcxxabi libunwind
    git -C llvm-project log --oneline -1

# Compila LLVM libc en full build y la instala en build/sysroot (headers, libc.a, crt1.o).
# malloc es Scudo (compiler-rt), el allocator endurecido de LLVM: en full build no hay otro.
# Scudo cuelga de COMPILER_RT_BUILD_SANITIZERS: apagarlo deja la libc sin malloc/free.
[doc("Compila e instala LLVM libc (full build, Scudo, builtins) y la UAPI del kernel en build/sysroot")]
llvm-libc:
    #!/usr/bin/env bash
    set -euo pipefail
    cd "{{root}}"
    [[ -f llvm-project/libc/CMakeLists.txt ]] || { echo "sin LLVM — corré 'just llvm-libc-fetch'" >&2; exit 1; }
    # Los parches de midland-libc a LLVM libc (libc/patches/llvm, numerados; anexo C.15 del RFC 0001) van
    # sobre una COPIA del fuente del commit fijado, no sobre el submódulo: el submódulo queda igual a su
    # hash y lo pueden compartir varios checkouts (acá llvm-project es un enlace). La copia es un repo de
    # git propio (build/llvm-libc-src), así cada parche se aplica en orden y se saltea si ya está, como
    # patches/mesa en radv-midland. Si cambia el commit, la copia se rehace; si cambian los parches, vuelve
    # a su commit base y se aplican todos (ninja recompila sólo lo que tocan).
    src=build/llvm-libc-src
    commit=$(git -C llvm-project rev-parse HEAD)
    sello="$(cat libc/patches/llvm/*.patch | sha256sum | cut -c1-64)"
    if [[ "$(cat "$src/.midland-commit" 2>/dev/null)" != "$commit" ]]; then
      echo "==> copia del fuente de LLVM en $commit → $src"
      rm -rf "$src"; mkdir -p "$src"
      git -C llvm-project archive "$commit" libc runtimes cmake llvm/cmake llvm/utils/lit llvm/utils/llvm-lit \
        third-party compiler-rt | tar -x -C "$src"
      git -C "$src" init -q
      git -C "$src" add -A
      git -C "$src" -c user.name=midland -c user.email=midland@localhost commit -q -m "llvm-project $commit"
      echo "$commit" > "$src/.midland-commit"
    fi
    if [[ "$(cat "$src/.midland-sello" 2>/dev/null)" != "$sello" ]]; then
      git -C "$src" checkout -q -- . && git -C "$src" clean -fdq -e .midland-commit
    fi
    for p in libc/patches/llvm/*.patch; do
      if git -C "$src" apply --reverse --check "$PWD/$p" 2>/dev/null; then continue; fi
      git -C "$src" apply "$PWD/$p" || { echo "FALLA: no aplica $p sobre LLVM $commit" >&2; exit 1; }
      echo "==> aplicado $p"
    done
    echo "$sello" > "$src/.midland-sello"
    b=build/llvm-libc
    # Un build configurado antes sobre llvm-project/runtimes (sin los parches): cmake no deja cambiarle el
    # fuente, así que se empieza de nuevo.
    if [[ -f "$b/CMakeCache.txt" ]] && ! grep -q "^CMAKE_HOME_DIRECTORY:INTERNAL=$PWD/$src/runtimes$" "$b/CMakeCache.txt"; then
      echo "==> $b estaba configurado sobre otro fuente: se borra y se configura sobre $src"
      rm -rf "$b"
    fi
    if [[ ! -f "$b/build.ninja" ]]; then
      cmake -S "$src/runtimes" -B "$b" -G Ninja \
        -DLLVM_ENABLE_RUNTIMES="libc;compiler-rt" -DLLVM_LIBC_FULL_BUILD=ON \
        -DLLVM_LIBC_INCLUDE_SCUDO=ON -DCOMPILER_RT_BUILD_SCUDO_STANDALONE_WITH_LLVM_LIBC=ON \
        -DCOMPILER_RT_BUILD_GWP_ASAN=OFF -DCOMPILER_RT_SCUDO_STANDALONE_BUILD_SHARED=OFF \
        -DCOMPILER_RT_BUILD_XRAY=OFF \
        -DCOMPILER_RT_BUILD_LIBFUZZER=OFF -DCOMPILER_RT_BUILD_PROFILE=OFF \
        -DCOMPILER_RT_BUILD_MEMPROF=OFF -DCOMPILER_RT_BUILD_ORC=OFF -DCOMPILER_RT_BUILD_CTX_PROFILE=OFF \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
        -DLLVM_USE_LINKER=lld \
        -DCMAKE_INSTALL_PREFIX="{{root}}/build/sysroot"
    fi
    ninja -C "$b" libc
    ninja -C "$b" install-libc
    # compiler-rt builtins: lo que el compilador llama solo (división de 128 bits, etc.; libc++ los
    # usa en <format>). El build de libc ya los configura; acá se compilan y se copian al sysroot.
    ninja -C "$b" clang_rt.builtins-x86_64
    cp "$b/compiler-rt/lib/linux/libclang_rt.builtins-x86_64.a" "{{root}}/build/sysroot/lib/"
    # Headers de la UAPI del kernel fijado (linux/futex.h, asm/unistd.h…): los pide LLVM libc
    # y los pide la parte C23. Kbuild fuera del árbol, el submódulo queda intacto.
    [[ -f "{{kernel}}/Makefile" ]] || { echo "FALLA: no está el kernel fijado en {{kernel}} (core/uapi del árbol, con su submódulo linux): corré 'just kernel' en core/uapi" >&2; exit 1; }
    make -s -C "{{kernel}}" O="{{root}}/build/kernel-headers" ARCH=x86_64 headers_install \
      INSTALL_HDR_PATH="{{root}}/build/sysroot"

# libc++, libc++abi y libunwind de LLVM sobre LLVM libc + la parte C23 (nada de libstdc++ ni
# libgcc_s de GNU). Estáticas: LLVM libc no soporta linking dinámico. Hardening "fast" de libc++.
# Threads: backend externo (libc/include/__external_threading), porque pthread_t de LLVM libc es
# un struct y el backend pthread de libc++ lo trata como escalar.
# Requiere 'just llvm-libc' y los overlays de libc/include (fuente, no hace falta compilar libc/).
[doc("Compila libc++, libc++abi y libunwind sobre la libc de MidlandUI")]
libcxx:
    #!/usr/bin/env bash
    set -euo pipefail
    cd "{{root}}"
    s="$PWD/build/sysroot"
    [[ -f "$s/lib/libc.a" ]] || { echo "sin LLVM libc — corré 'just llvm-libc'" >&2; exit 1; }
    t=x86_64-unknown-linux-llvm
    flags="-nostdinc -I$PWD/libc/include -isystem$s/include -idirafter$(clang -print-resource-dir)/include"
    b=build/libcxx
    if [[ ! -f "$b/build.ninja" ]]; then
      cmake -S llvm-project/runtimes -B "$b" -G Ninja \
        -DLLVM_ENABLE_RUNTIMES="libcxx;libcxxabi;libunwind" \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$s" \
        -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_ASM_COMPILER=clang \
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

# Cross file de Meson para todo lo que se compila contra la libc de MidlandUI (libc/ y Mesa):
# headers de libc++, overlays de libc/include, LLVM libc y UAPI del kernel; nada del host.
[private]
_cross:
    #!/usr/bin/env bash
    set -euo pipefail
    cd "{{root}}"
    s="$PWD/build/sysroot"
    rd="$(clang -print-resource-dir)/include"
    t=x86_64-unknown-linux-llvm
    mkdir -p build
    cat > build/midland.ini <<EOF
    [binaries]
    c = 'clang'
    cpp = 'clang++'
    c_ld = 'lld'
    cpp_ld = 'lld'
    ar = 'llvm-ar'
    strip = 'llvm-strip'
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
# libc/rt (Rust) trae midland-uapi por git (core/uapi, rama feat/poc); en el árbol ~/midland2, el [patch] de
# ~/midland2/.cargo/config.toml lo toma de la carpeta core/uapi. Ya no hace falta generarlo antes.
[doc("Compila la parte C23 (libc/), corre sus tests y verifica que los binarios sean estáticos")]
libc: _cross
    #!/usr/bin/env bash
    set -euo pipefail
    cd "{{root}}"
    s="$PWD/build/sysroot"
    [[ -f "$s/lib/libc.a" ]] || { echo "sin LLVM libc — corré 'just llvm-libc'" >&2; exit 1; }
    b=build/libc
    [[ -f "$b/build.ninja" ]] || meson setup "$b" libc --cross-file build/midland.ini -Dsysroot="$s"
    meson test -C "$b" --print-errorlogs
    fail=0
    for bin in $(find "$b" -maxdepth 1 -type f -executable); do
      if readelf -lW "$bin" | grep -qE 'INTERP|DYNAMIC' || readelf -d "$bin" | grep -q NEEDED; then
        echo "    ✗ $(basename "$bin") no es estático o pide librerías" >&2; fail=1
      else
        echo "    ✓ $(basename "$bin"): estático, sin PT_INTERP, sin NEEDED ($(stat -c %s "$bin") bytes)"
      fi
    done
    exit $fail

# Contrato del gancho v2.2 R1: en un binario con la isla de la libc, las funciones que reciben un
# pthread_t tienen que venir de la isla (libc/rt), nunca de libc.a: las de LLVM desreferencian
# __attrib, y con un handle de un hilo de Midland caerían. Cada función de LLVM libc define, además
# del nombre de C, su alias C++ con la versión (LLVM_LIBC_FUNCTION: _ZN19__llvm_libc_22_1_8_<n><nombre>E):
# si ese alias está en el binario, entró el objeto de LLVM. Las que LLVM no tiene (getattr_np,
# getcpuclockid, kill, *schedparam) tienen que estar definidas igual. thrd_current entra en la lista:
# la isla lo reemplaza (= pthread_self) sin arrastrar el thrd_current.cpp.o de LLVM.
# También:
# - falla sobre un binario sin símbolos (strippeado): no pasa en vacío;
# - si el binario tiene __cxa_thread_atexit, tiene que ser el de la isla (lleva su aviso), no el de
#   libc++abi: es la regla del orden de enlace (la isla, libmidland-c.a, ANTES que libc++.a y
#   libc++abi.a; si no, lld da "duplicate symbol" o toma el de libc++abi).
[doc("El binario usa las funciones de pthread_t de la isla y no las de LLVM libc")]
check-isla binario:
    #!/usr/bin/env bash
    set -euo pipefail
    b="{{binario}}"
    [[ -f "$b" ]] || { echo "FALLA: no existe $b" >&2; exit 1; }
    syms=$(llvm-nm "$b" 2>/dev/null || true)
    n=$(grep -c . <<< "$syms" || true)
    (( n > 100 )) || { echo "FALLA: $b no tiene tabla de símbolos ($n): no se puede verificar (¿strippeado?)" >&2; exit 1; }
    lista="pthread_equal pthread_join pthread_detach pthread_setname_np pthread_getname_np pthread_getattr_np
           pthread_getcpuclockid pthread_kill pthread_setschedparam pthread_getschedparam thrd_current thrd_equal
           thrd_join thrd_detach"
    malas=0
    for f in $lista; do
      alias="_ZN19__llvm_libc_22_1_8_${#f}${f}E"
      if grep -q " $alias" <<< "$syms"; then
        echo "FALLA: $f viene de libc.a (está $alias)" >&2; malas=$((malas + 1))
      elif grep -qE " [TW] $f$" <<< "$syms"; then
        echo "    $f: de la isla"
      else
        echo "    $f: no está en el binario (nadie la usa)"
      fi
    done
    if grep -qE " [TW] __cxa_thread_atexit$" <<< "$syms"; then
      if grep -qa "thread_local de C++ registrado despu" "$b"; then
        echo "    __cxa_thread_atexit: de la isla"
      else
        echo "FALLA: __cxa_thread_atexit no es el de la isla (orden de enlace: la isla antes que libc++abi)" >&2; malas=$((malas + 1))
      fi
    fi
    (( malas == 0 )) || { echo "FALLA: $malas función(es) de pthread_t de LLVM en $b" >&2; exit 1; }
    echo "check-isla: OK ($b)"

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
    clang --target=x86_64-unknown-linux-llvm -std=c23 -O2 -Wall -Wextra -Werror -nostdinc -I"$PWD/libc/include" \
      -isystem"$s/include" -idirafter"$(clang -print-resource-dir)/include" -c tests/stdio/sonda_stdio.c -o "$out/sonda.o"
    read -ra cmd <<< "$(ninja -C "$m" -t commands src/amd/vulkan/libvulkan_radeon.so | tail -1)"
    args=(); skip=0
    for tok in "${cmd[@]:1}"; do
      if (( skip )); then skip=0; continue; fi
      case "$tok" in
        -o|-Wl,--version-script) skip=1 ;;
        -shared|-fPIC|-pthread|-Wl,-Bsymbolic|-Wl,-soname,*|-Wl,--no-undefined) ;;
        */build/libc/libmidland-c.a) args+=("$PWD/build/libc/libmidland-c.a") ;;
        */build/sysroot/*) args+=("$s/${tok##*/build/sysroot/}") ;;
        *) args+=("$tok") ;;
      esac
    done
    wraps=(); for f in fopen fdopen open_memstream popen fclose pclose fflush fwrite fputs fputc vfprintf fprintf; do wraps+=("-Wl,--wrap=$f"); done
    bin="$out/vk_render_sonda"
    (cd "$m" && clang++ -o "$bin" "$ui/radv-tests/vk_render.o" "$out/sonda.o" "${wraps[@]}" "${args[@]}")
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
        */build/libc/libmidland-c.a) args+=("$PWD/build/libc/libmidland-c.a") ;;
        */build/sysroot/*) args+=("$s/${tok##*/build/sysroot/}") ;;
        *) args+=("$tok") ;;
      esac
    done
    bin="$out/vk_render"
    (cd "$m" && clang++ -o "$bin" "$ui/radv-tests/vk_render.o" "${args[@]}")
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

# Swift (el toolchain, el runtime, el puente Swift–Rust, swift-exec y sus pruebas) vive en core/swift desde el
# 2026-12-02: allá, `just swift-runtime` y `just swift-exec-test`. check-isla, arriba, sigue acá: es el contrato
# de la isla de la libc, y core/swift, los frameworks y las apps lo llaman con `just --justfile <core/libc>/justfile`.

# La suite de core/libc: la libc y sus datos por hilo y las reglas duras. Lo de los otros repos de core (Swift, en
# core/swift) corre en su suite. Lo que no puede correr en el entorno sale SKIP (77), nunca OK.
[doc("La suite de core/libc: libc y check (build/suite.txt)")]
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
    echo "# just suite (core/libc), $(date -Is), HEAD $(git rev-parse --short HEAD), $(whoami)"
    paso "just libc" just libc
    for n in 1 2 3 4 5 6 7 8; do paso "tsd $n" timeout 30 build/libc/tsd "$n"; done
    paso "just check" just check
    echo; echo "######## resumen"
    printf '%s\n' "${resumen[@]}"
    echo "######## $fallas fallas · salida entera en build/suite.txt"
    (( fallas == 0 ))

# ─────────────────────────────────────────────────────────────
# Lo común a los repos de core: las reglas duras, el toolchain igual en todo el árbol y el Cargo.lock.
# ─────────────────────────────────────────────────────────────

# Corre todas las verificaciones de reglas duras, y que el toolchain y el target sean los de core/uapi.
check: check-no-libc check-no-gnu-target check-igual-al-arbol
    @echo "==> reglas duras OK"

# rust-toolchain.toml y el target propio (targets/x86_64-unknown-linux-midland.json) son copias en cada repo:
# un enlace a otro repo se rompe en silencio (el PoC de estructura vio a rustup caer a stable sin avisar). La
# fuente es core/uapi; esto falla si la copia de este repo es distinta. Fuera del árbol no puede comparar: falla.
[doc("Que rust-toolchain.toml y el target propio sean iguales a los de core/uapi")]
check-igual-al-arbol:
    #!/usr/bin/env bash
    set -euo pipefail
    cd "{{root}}"
    u="{{arbol}}/core/uapi"
    [[ -f "$u/rust-toolchain.toml" ]] || { echo "FALLA: no está core/uapi en el árbol ($u): no se pudo comparar el toolchain" >&2; exit 1; }
    fail=0
    for par in "rust-toolchain.toml rust-toolchain.toml" \
               "targets/x86_64-unknown-linux-midland.json generator/targets/x86_64-unknown-linux-midland.json"; do
      set -- $par
      if [[ "$(realpath "$1")" == "$(realpath "$u/$2")" ]]; then echo "    $1: es la fuente (core/uapi)"; continue; fi
      if cmp -s "$1" "$u/$2"; then echo "    $1: igual a core/uapi/$2"
      else echo "FALLA: $1 no es igual a core/uapi/$2" >&2; diff "$u/$2" "$1" >&2 || true; fail=1; fi
    done
    exit $fail

# El Cargo.lock que se commitea es el de GitLab. En el árbol, el [patch] de ~/midland2/.cargo/config.toml lo
# reescribe (saca las líneas `source` de los crates parchados): esto lo regenera con cargo corriendo desde
# `/`, fuera del árbol (cargo busca su config subiendo desde el directorio actual, no desde el manifiesto), así
# que resuelve contra https://gitlab.com/midland2/…, y después verifica que resuelva con --locked.
[doc("Regenera el Cargo.lock contra GitLab (sin el [patch] del árbol) y lo verifica con --locked")]
lock:
    #!/usr/bin/env bash
    set -euo pipefail
    export PATH="$HOME/.cargo/bin:$PATH" CARGO_NET_GIT_FETCH_WITH_CLI=true
    # Desde `/`, rustup no ve el rust-toolchain.toml del repo: se le pasa el canal explícito.
    export RUSTUP_TOOLCHAIN=$(sed -n 's/^channel = "\(.*\)"/\1/p' "{{root}}/rust-toolchain.toml")
    cd /
    for m in Cargo.toml libc/rt/Cargo.toml; do
      man="{{root}}/$m"; lk="$(dirname "$man")/Cargo.lock"
      echo "==> $m"
      # Sólo se mueven los crates de midland2 (al último commit de su rama); lo de crates.io queda como está.
      git -C "{{root}}" checkout -q -- "${lk#{{root}}/}" 2>/dev/null || true
      ps=$(cargo metadata --manifest-path "$man" --format-version 1 2>/dev/null \
           | python3 -c 'import json,sys; print(" ".join(sorted({"-p "+p["name"] for p in json.load(sys.stdin)["packages"] if (p.get("source") or "").startswith("git+https://gitlab.com/midland2/")})))')
      if [[ -n "$ps" ]]; then cargo update --manifest-path "$man" --quiet $ps; else cargo generate-lockfile --manifest-path "$man" --quiet; fi
      cargo metadata --manifest-path "$man" --locked --format-version 1 >/dev/null
      grep -A2 '^name = "midland-' "$lk" | grep '^source = "git+https://gitlab.com/midland2/' | sort -u | sed 's/^/    /' \
        || echo "    (sin dependencias de midland2)"
    done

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
    declare -A host_tools=(
      # El backend del generador de UAPI: lee el IR (JSON) y escribe el crate midland-uapi
      # (build/midland-ui/midland-uapi) y su oráculo. Lo generado es no_std y no depende de él.
      [generator/backend-rust]="genera midland-uapi (fuente Rust); corre en el host"
      # Las pruebas con Miri y loom de la lógica pura del malloc de Midland (RFC 0004 §6, paso 4;
      # aprobado por William, 2026-11-20: "si instala ambas herramientas. desde que gnu no entre al
      # binario estoy ok"). Compila los módulos de rust/midland-alloc para el host; loom arrastra el
      # crate libc del host. Nada de esto entra en un binario: el allocator no depende de este crate.
      [tools/malloc-logica]="prueba con Miri y loom la cola y las corridas del malloc; corre en el host"
    )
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
      # Si cargo falla, el check FALLA: un chequeo que no corre no aprueba. Sin --locked: en el árbol, el [patch]
      # de ~/midland2/.cargo/config.toml reescribe el Cargo.lock (lo audita lo local, que es lo que se va a
      # commitear), y el lock de GitLab lo verifica `just lock`.
      if ! tree=$(cd "$w" && RUSTC_BOOTSTRAP=1 cargo tree --offline --workspace -e normal,build --prefix none 2>&1); then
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
      # El mapa es el mismo en los cinco repos de core: una herramienta que no es archivo de este repo se
      # audita en el suyo.
      if [[ -z "$(git ls-files -- "$t/Cargo.toml")" ]]; then
        echo "    $t: herramienta del host de otro repo de core, no de este (se audita allá)"; continue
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
