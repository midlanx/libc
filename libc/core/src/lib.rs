//! midlanx-core entero, sin agregarle nada: ver Cargo.toml.
#![no_std]

extern crate midlanx_core;

#[cfg(feature = "prueba")]
extern crate alloc;
#[cfg(feature = "prueba")]
mod prueba;
