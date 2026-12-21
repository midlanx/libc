//! Lo que la isla hace con el kernel: no hay syscalls ni constantes de la UAPI a mano acá. Los números, los
//! tipos y los valores salen de `midland-uapi` (el mismo kernel fijado que el IR de core-generator); esto sólo
//! junta los pasos que la isla repite.

use midland_uapi::{consts, fd, raw};

/// El tid del thread actual, directo al kernel (sin el caché de LLVM, que vive en su `self`).
#[inline]
pub fn gettid() -> i32 {
    unsafe { raw::gettid() as i32 }
}

pub fn exit_group(status: i32) -> ! {
    // `exit_group` no vuelve (kernel/exit.c: do_group_exit), y el crate lo declara `-> !`. Pero `raw::exit_group`
    // termina en `unreachable_unchecked`: si la syscall volviera (INFERENCIA, no medido: un filtro seccomp con
    // SECCOMP_RET_ERRNO sobre exit_group), el resultado sería comportamiento indefinido, no un error ruidoso. Antes
    // la isla caía en `exit` si fallaba. Hacerlo ruidoso desde acá pediría el número de syscall a mano (`nr` es
    // `pub(crate)` en el crate) o `raw::exit`, que tiene el mismo `unreachable_unchecked`: depende de core-generator
    // (propuesta en CLAUDE.md, "Pendiente").
    unsafe { raw::exit_group(status) }
}

/// Un aviso a stderr, con write(2) directo (nunca stdio).
pub fn warn(msg: &str) {
    unsafe { raw::write(2, msg.as_ptr(), msg.len() as u64) };
}

/// Mensaje a stderr y SIGABRT (regla 5: fallar ruidoso), sin pasar por stdio.
pub fn die(msg: &str) -> ! {
    warn(msg);
    // tgkill al propio hilo: la señal llega antes de volver de la syscall (un kill al proceso
    // la puede tomar otro hilo, y éste llegaría antes a exit_group).
    unsafe { raw::tgkill(raw::getpid() as i32, gettid(), consts::SIGABRT as i32) };
    exit_group(134)
}

/// `-errno` del kernel como `errno` (positivo); 0 si no fue error. El rango de errores del kernel ([-MAX_ERRNO, -1])
/// lo decide `midland_uapi::fd::check`, no un número acá.
#[inline]
pub fn errno_de(r: isize) -> i32 {
    match fd::check(r) {
        Err(e) => e.0 as i32,
        Ok(_) => 0,
    }
}
