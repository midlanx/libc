// <alloca.h>: LLVM libc no lo trae. alloca es un intrínseco del compilador, no una función de
// libc; por eso no hay símbolo que enlazar.
#pragma once

#define alloca(size) __builtin_alloca(size)
