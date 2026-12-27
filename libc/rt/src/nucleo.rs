//! Lo que la isla usa de midlanx-core: sus funciones `midlanx_*` con ABI de C (`src/c_abi.rs` de ese repo).
//!
//! La isla **no** trae midlanx-core adentro: el binario tiene una sola copia, o habría dos heaps. En un binario de C o
//! Swift la pone `libmidlanx-core.a` (`libc/core`); en uno con Rust de Midland, la que ya trae la app, con la feature
//! `c-abi` prendida.

use core::ffi::c_void;

/// Un hilo creado por [`midlanx_thread_create`]. Sólo se mira su primera palabra, [`RAW_MAGIC`].
#[repr(C)]
pub struct RawThread {
    _opaco: [u8; 0],
}

/// `midlanx_core::thread::RAW_MAGIC`: "MIDTHRD!" en ASCII.
pub const RAW_MAGIC: u64 = u64::from_be_bytes(*b"MIDTHRD!");

/// `midlanx_core::thread::RawAttr`.
#[repr(C)]
pub struct RawAttr {
    pub stack: *mut c_void,
    pub stack_size: usize,
    pub guard_size: usize,
    pub detached: i32,
}

/// `midlanx_core::thread::RawInfo`.
#[repr(C)]
pub struct RawInfo {
    pub attr: RawAttr,
    pub tid: u32,
}

unsafe extern "C" {
    pub fn midlanx_malloc(size: usize, align: usize) -> *mut c_void;
    pub fn midlanx_zalloc(size: usize, align: usize) -> *mut c_void;
    pub fn midlanx_realloc(p: *mut c_void, size: usize) -> *mut c_void;
    pub fn midlanx_free(p: *mut c_void);
    pub fn midlanx_usable_size(p: *const c_void) -> usize;
    pub fn midlanx_fork_prepare();
    pub fn midlanx_fork_parent();
    pub fn midlanx_fork_child();
    pub fn midlanx_thread_create(
        out: *mut *mut RawThread,
        attr: *const RawAttr,
        f: extern "C" fn(*mut c_void) -> *mut c_void,
        arg: *mut c_void,
    ) -> i32;
    pub fn midlanx_thread_join(t: *mut RawThread, ret: *mut *mut c_void) -> i32;
    pub fn midlanx_thread_detach(t: *mut RawThread) -> i32;
    pub fn midlanx_thread_exit(ret: *mut c_void) -> !;
    pub fn midlanx_thread_self() -> *mut RawThread;
    pub fn midlanx_thread_info(t: *const RawThread, out: *mut RawInfo);
}
