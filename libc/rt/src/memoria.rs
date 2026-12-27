//! `malloc` y compañía, sobre el malloc de midlanx-core ([`crate::nucleo`]): el único heap del proceso. Un bloque que
//! pidió Rust lo puede liberar C, y al revés.
//!
//! Acá están las reglas de C y POSIX que el malloc de Midland no conoce: `errno`, los punteros nulos, las alineaciones
//! válidas y el desborde de `calloc`. Un `free` de algo que no es un bloque en uso aborta con un mensaje.

use crate::nucleo::*;
use core::ffi::c_void;
use core::ptr::null_mut;
use midland_uapi::consts::{EINVAL, ENOMEM};

/// `alignof(max_align_t)` en x86_64: lo que garantiza `malloc`.
const ALIGN: usize = 16;

unsafe extern "C" {
    fn __llvm_libc_errno() -> *mut i32;
}

fn o_enomem(p: *mut c_void) -> *mut c_void {
    if p.is_null() {
        unsafe { *__llvm_libc_errno() = ENOMEM as i32 };
    }
    p
}

#[unsafe(no_mangle)]
pub extern "C" fn malloc(n: usize) -> *mut c_void {
    o_enomem(unsafe { midlanx_malloc(n, ALIGN) })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn free(p: *mut c_void) {
    if !p.is_null() {
        unsafe { midlanx_free(p) }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn calloc(n: usize, size: usize) -> *mut c_void {
    match n.checked_mul(size) {
        Some(total) => o_enomem(unsafe { midlanx_zalloc(total, ALIGN) }),
        None => o_enomem(null_mut()),
    }
}

/// `realloc(p, 0)` libera y devuelve nulo, como Scudo y glibc (en C23 no está definido).
#[unsafe(no_mangle)]
pub unsafe extern "C" fn realloc(p: *mut c_void, n: usize) -> *mut c_void {
    if p.is_null() {
        return malloc(n);
    }
    if n == 0 {
        unsafe { midlanx_free(p) };
        return null_mut();
    }
    o_enomem(unsafe { midlanx_realloc(p, n) })
}

/// Cualquier potencia de dos y cualquier tamaño (C17): el tamaño no tiene que ser múltiplo de la alineación.
#[unsafe(no_mangle)]
pub extern "C" fn aligned_alloc(align: usize, n: usize) -> *mut c_void {
    if !align.is_power_of_two() {
        unsafe { *__llvm_libc_errno() = EINVAL as i32 };
        return null_mut();
    }
    o_enomem(unsafe { midlanx_malloc(n, align.max(ALIGN)) })
}

/// Devuelve el error; no toca `errno` ni, si falla, `*out` (POSIX).
#[unsafe(no_mangle)]
pub unsafe extern "C" fn posix_memalign(out: *mut *mut c_void, align: usize, n: usize) -> i32 {
    if !align.is_power_of_two() || !align.is_multiple_of(size_of::<*mut c_void>()) {
        return EINVAL as i32;
    }
    let p = unsafe { midlanx_malloc(n, align.max(ALIGN)) };
    if p.is_null() {
        return ENOMEM as i32;
    }
    unsafe { *out = p };
    0
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn malloc_usable_size(p: *const c_void) -> usize {
    if p.is_null() { 0 } else { unsafe { midlanx_usable_size(p) } }
}
