//! El lado de Rust de libc/tests/rust_c.c. No está en libmidlanx-core.a.

use alloc::vec;
use alloc::vec::Vec;
use core::ffi::c_void;

#[unsafe(no_mangle)]
pub extern "C" fn prueba_pide(n: usize) -> *mut u8 {
    vec![0x5a_u8; n].leak().as_mut_ptr()
}

/// # Safety
/// `p` es un bloque de `n` bytes del malloc de la libc, y pasa a ser de acá.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn prueba_libera(p: *mut u8, n: usize) -> i32 {
    let v = unsafe { Vec::from_raw_parts(p, n, n) };
    v.iter().all(|b| *b == 0xa5) as i32
}

#[unsafe(no_mangle)]
pub extern "C" fn prueba_hilo(f: extern "C" fn(*mut c_void) -> *mut c_void, arg: *mut c_void) -> *mut c_void {
    let arg = arg as usize;
    midlanx_core::thread::spawn(move || f(arg as *mut c_void) as usize).expect("spawn").join() as *mut c_void
}
