//! Syscalls crudas (x86_64): la isla no se llama a sí misma para hablar con el kernel.

use core::arch::asm;

pub const SYS_FUTEX: usize = 202;
pub const SYS_GETTID: usize = 186;
pub const SYS_EXIT: usize = 60; // exit_group cae en exit si falla
pub const SYS_EXIT_GROUP: usize = 231;
pub const SYS_WRITE: usize = 1;
pub const SYS_SCHED_SETSCHEDULER: usize = 144;
pub const SYS_SCHED_GETSCHEDULER: usize = 145;
pub const SYS_SCHED_GETPARAM: usize = 143;
pub const SYS_TGKILL: usize = 234;
pub const SYS_GETPID: usize = 39;

/// Devuelve el resultado crudo del kernel (`-errno` en error).
#[inline]
pub unsafe fn sc(n: usize, a: usize, b: usize, c: usize, d: usize, e: usize, f: usize) -> isize {
    let r: isize;
    unsafe {
        asm!("syscall", inlateout("rax") n as isize => r, in("rdi") a, in("rsi") b, in("rdx") c,
             in("r10") d, in("r8") e, in("r9") f, lateout("rcx") _, lateout("r11") _, options(nostack));
    }
    r
}

/// El tid del thread actual, directo al kernel (sin el caché de LLVM, que vive en su `self`).
#[inline]
pub fn gettid() -> i32 {
    unsafe { sc(SYS_GETTID, 0, 0, 0, 0, 0, 0) as i32 }
}

pub fn exit_group(status: i32) -> ! {
    loop {
        unsafe {
            sc(SYS_EXIT_GROUP, status as usize, 0, 0, 0, 0, 0);
            sc(SYS_EXIT, status as usize, 0, 0, 0, 0, 0);
        }
    }
}

/// Un aviso a stderr, con write(2) directo (nunca stdio).
pub fn warn(msg: &str) {
    unsafe { sc(SYS_WRITE, 2, msg.as_ptr() as usize, msg.len(), 0, 0, 0) };
}

/// Mensaje a stderr y SIGABRT (regla 5: fallar ruidoso), sin pasar por stdio.
pub fn die(msg: &str) -> ! {
    unsafe {
        sc(SYS_WRITE, 2, msg.as_ptr() as usize, msg.len(), 0, 0, 0);
        // tgkill al propio hilo: la señal llega antes de volver de la syscall (un kill al proceso
        // la puede tomar otro hilo, y éste llegaría antes a exit_group).
        let pid = sc(SYS_GETPID, 0, 0, 0, 0, 0, 0);
        sc(SYS_TGKILL, pid as usize, gettid() as usize, 6, 0, 0, 0);
    }
    exit_group(134)
}
