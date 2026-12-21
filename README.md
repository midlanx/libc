# midland2/core/libc

midland-libc, la libc de la isla para Mesa, libc++ y el runtime de Swift: LLVM libc 22.1.8 con Scudo, más lo
que le falta en C23 y en Rust (`libc/`), y libc++ sobre ella. Estática, sin glibc y sin nada de la distro. Los
otros repos usan lo compilado de acá (`build/sysroot`, `build/libc/libmidland-c.a`) por la ruta del árbol
`~/midland2`. Swift (el runtime 6.3.3 compilado contra esta libc y el ejecutor de Swift Concurrency sobre hilos de
Midland) vive en [core/swift](https://gitlab.com/midland2/core/swift) desde el 2026-12-02.

```bash
just llvm-libc-fetch && just setup   # LLVM, LLVM libc, libc++ y nuestra libc (pide el kernel de core/uapi)
just suite                           # libc y check
```

## Cómo arranca Midland sin un círculo

El kernel nunca dependió de la libc; dependen de ella las herramientas que lo construyen (make, sh, clang, lld).
Esas herramientas corren la primera vez en otra máquina, y después sobre Midland mismo, con una libc cuya capa de
kernel sale del IR de [core/generator](https://gitlab.com/midland2/core/generator). La explicación completa está en
[docs/18-el-arranque-sin-circulo.md](docs/18-el-arranque-sin-circulo.md).

![Las etapas y la diferencia entre construir y correr](docs/img/18-el-arranque.svg)

## El runtime: un núcleo y dos contratos (pre-RFC, modo PoC)

Lo que un binario necesita además del kernel (arranque, memoria, hilos y locks, el fin, las fallas) se escribe una
sola vez, en Rust y sobre el kernel: el núcleo del runtime, en `core/rt`. Encima hay dos contratos: el de Midland
(Rust, con ownership) y el de POSIX (la ABI de C, que es esta libc). La libc depende del runtime, nunca al revés; los
dos heaps son el mismo malloc (`core/alloc`) con dos instancias.

**La semántica de POSIX no se filtra al núcleo** (William, 2026-12-02). POSIX trae obligaciones que el contrato de
Midland no quiere: un `pthread_t` para cualquier hilo (incluso los que no creó), los destructores de datos por hilo
repetidos hasta 4 veces, `fork` con locks tomados, `errno` por hilo, la cancelación y las señales asíncronas. El
núcleo tiene que **permitir** todo eso sin **imponérselo** a Midland (por ejemplo, el gancho de fin de hilo existe para
que la fachada POSIX corra sus destructores; un hilo de Midland no paga por ellos). **Si algo, por alguna razón, tiene
que imponerse sí o sí, va detrás de una feature, para apagarlo y no usarlo en Midland.**

Ver `CLAUDE.md`: el árbol `~/midland2`, las reglas, cómo está organizada la libc y las fallas de LLVM libc.
