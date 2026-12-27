# midlanx/libc — el contrato de la isla, para cualquier binario enlazado con la libc de Midland.
#
# Vive aparte del justfile del repo para que viaje en el SDK (share/just/isla.just) tal cual:
#   just --justfile <sdk>/share/just/isla.just check-isla <binario>
# El justfile del repo lo importa (`import 'isla.just'`), así que en el repo es `just check-isla <binario>`.
#
# Autocontenido: no usa variables del justfile del repo. llvm-nm con la misma versión mayor de LLVM que el
# compilador del SDK (llvm_cc en el justfile del repo): se cambian juntos.

isla_nm := "llvm-nm-23"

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
#   libc++abi.a; si no, lld da "duplicate symbol" o toma el de libc++abi);
# - los hilos y el malloc son los de midlanx-core, y hay uno solo: falla si pthread_create o thrd_create son los de LLVM,
#   si malloc y free vienen de otro lado, si quedó algo de Scudo o si no hay exactamente una midlanx-core.
# [no-cd]: el binario se busca desde donde se llama a just, no desde el directorio de este archivo.
[no-cd]
[doc("El binario usa los hilos y el malloc de la isla, no los de LLVM libc, y una sola midlanx-core")]
check-isla binario:
    #!/usr/bin/env bash
    set -euo pipefail
    b="{{binario}}"
    [[ -f "$b" ]] || { echo "FALLA: no existe $b" >&2; exit 1; }
    syms=$({{isla_nm}} "$b" 2>/dev/null || true)
    n=$(grep -c . <<< "$syms" || true)
    (( n > 100 )) || { echo "FALLA: $b no tiene tabla de símbolos ($n): no se puede verificar (¿strippeado?)" >&2; exit 1; }
    lista="pthread_equal pthread_join pthread_detach pthread_setname_np pthread_getname_np pthread_getattr_np
           pthread_getcpuclockid pthread_kill pthread_setschedparam pthread_getschedparam thrd_current thrd_equal
           thrd_join thrd_detach pthread_create pthread_exit thrd_create thrd_exit
           malloc free calloc realloc aligned_alloc"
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
    if grep -q 'scudo' <<< "$syms"; then
      echo "FALLA: hay un segundo malloc, Scudo: $(grep -c scudo <<< "$syms") símbolos" >&2; malas=$((malas + 1))
    fi
    # La isla llama al malloc por midlanx_malloc; cada midlanx-core define midlanx_core_heap. Dos no enlazan, pero si a
    # una la hicieron local (objcopy), el enlace no lo ve: se cuentan todas.
    cores=$(grep -cE ' [A-Za-z] midlanx_core_heap$' <<< "$syms" || true)
    if (( cores == 1 )); then echo "    midlanx-core: una"
    else echo "FALLA: hay $cores midlanx-core en el binario, y tiene que haber una" >&2; malas=$((malas + 1)); fi
    (( malas == 0 )) || { echo "FALLA: $malas problema(s) en $b" >&2; exit 1; }
    echo "check-isla: OK ($b)"
