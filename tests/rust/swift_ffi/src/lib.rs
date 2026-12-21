//! RFC 0003 §5, PoC 4: el corte del FFI entre `midland-ui` (Swift) y `midland-ui-rs` (Rust). Sólo
//! mide: no es el motor.
//!
//! Un árbol retenido mínimo (nodos con id estable, propiedades, color, texto e hijos) que Swift
//! cambia de dos formas, para comparar:
//!
//! - **en lote:** `midland_ui_apply` recibe un arreglo de operaciones de 4 palabras de 32 bits
//!   (`[op, id, a, b]`) y, aparte, los bytes de los textos; una sola llamada por lote;
//! - **una llamada por cambio:** `midland_ui_set_f32`.
//!
//! Más `midland_ui_noop` (el cruce solo) y `midland_ui_apply_repeat` (aplicar sin cruzar: el piso).
//! Nada cruza el FFI con pánico: cada operación se valida y un error devuelve el índice de la
//! operación que falló (ver `midland_ffi.h`).
#![no_std]

extern crate alloc;
extern crate midland_rt;

use alloc::boxed::Box;
use alloc::string::String;
use alloc::vec::Vec;

pub const OP_CREATE: u32 = 1; // id, kind
pub const OP_SET_F32: u32 = 2; // id, prop (0..8), bits del f32
pub const OP_SET_COLOR: u32 = 3; // id, rgba
pub const OP_INSERT: u32 = 4; // parent, child (al final)
pub const OP_REMOVE: u32 = 5; // id: lo saca de su padre y lo borra con su subárbol
pub const OP_SET_TEXT: u32 = 6; // id, offset y largo en los bytes de texto (a = offset, b = largo)

pub const ERR_ID: u32 = 1; // id fuera de rango, o nodo que no existe
pub const ERR_OP: u32 = 2; // operación desconocida
pub const ERR_PROP: u32 = 3; // propiedad fuera de rango
pub const ERR_TEXT: u32 = 4; // texto fuera del buffer o no UTF-8
pub const ERR_TREE: u32 = 5; // insertar algo que ya tiene padre, o en sí mismo

const MAX_NODES: u32 = 1 << 20;
const NONE: u32 = u32::MAX;

#[derive(Clone)]
struct Node {
    alive: bool,
    #[allow(dead_code)] // lo guarda el árbol; esta prueba no lo consulta
    kind: u32,
    parent: u32,
    children: Vec<u32>,
    props: [f32; 8],
    color: u32,
    text: String,
}

impl Node {
    const EMPTY: Node =
        Node { alive: false, kind: 0, parent: NONE, children: Vec::new(), props: [0.0; 8], color: 0, text: String::new() };
}

pub struct Tree {
    nodes: Vec<Node>,
    alive: u32,
    last_error: u32,
}

impl Tree {
    fn node(&mut self, id: u32) -> Result<&mut Node, u32> {
        match self.nodes.get_mut(id as usize) {
            Some(n) if n.alive => Ok(n),
            _ => Err(ERR_ID),
        }
    }

    fn kill(&mut self, id: u32) {
        let children = core::mem::take(&mut self.nodes[id as usize].children);
        for c in children {
            self.kill(c);
        }
        self.nodes[id as usize] = Node::EMPTY;
        self.alive -= 1;
    }

    fn op(&mut self, w: &[u32], text: &[u8]) -> Result<(), u32> {
        let (op, id, a, b) = (w[0], w[1], w[2], w[3]);
        match op {
            OP_CREATE => {
                if id >= MAX_NODES {
                    return Err(ERR_ID);
                }
                if self.nodes.len() <= id as usize {
                    self.nodes.resize(id as usize + 1, Node::EMPTY);
                }
                let n = &mut self.nodes[id as usize];
                if n.alive {
                    return Err(ERR_ID);
                }
                *n = Node { alive: true, kind: a, ..Node::EMPTY };
                self.alive += 1;
            }
            OP_SET_F32 => {
                if a >= 8 {
                    return Err(ERR_PROP);
                }
                self.node(id)?.props[a as usize] = f32::from_bits(b);
            }
            OP_SET_COLOR => self.node(id)?.color = a,
            OP_INSERT => {
                let child = a;
                if id == child {
                    return Err(ERR_TREE);
                }
                self.node(id)?;
                if self.node(child)?.parent != NONE {
                    return Err(ERR_TREE);
                }
                self.nodes[child as usize].parent = id;
                self.nodes[id as usize].children.push(child);
            }
            OP_REMOVE => {
                let parent = self.node(id)?.parent;
                if parent != NONE {
                    let ch = &mut self.nodes[parent as usize].children;
                    if let Some(i) = ch.iter().position(|&c| c == id) {
                        ch.remove(i);
                    }
                }
                self.kill(id);
            }
            OP_SET_TEXT => {
                let (off, len) = (a as usize, b as usize);
                let bytes = text.get(off..off.checked_add(len).ok_or(ERR_TEXT)?).ok_or(ERR_TEXT)?;
                let s = core::str::from_utf8(bytes).map_err(|_| ERR_TEXT)?;
                let n = self.node(id)?;
                n.text.clear();
                n.text.push_str(s);
            }
            _ => return Err(ERR_OP),
        }
        Ok(())
    }

    fn apply(&mut self, ops: &[u32], text: &[u8]) -> i64 {
        for (i, w) in ops.chunks_exact(4).enumerate() {
            if let Err(e) = self.op(w, text) {
                self.last_error = e;
                return -(i as i64) - 1;
            }
        }
        self.last_error = 0;
        (ops.len() / 4) as i64
    }
}

/// Las operaciones y los textos que pasó Swift. `n_ops` operaciones de 4 palabras.
unsafe fn slices<'a>(ops: *const u32, n_ops: usize, text: *const u8, text_len: usize) -> (&'a [u32], &'a [u8]) {
    let o = if n_ops == 0 { &[][..] } else { unsafe { core::slice::from_raw_parts(ops, n_ops * 4) } };
    let t = if text_len == 0 { &[][..] } else { unsafe { core::slice::from_raw_parts(text, text_len) } };
    (o, t)
}

#[unsafe(no_mangle)]
pub extern "C" fn midland_ui_tree_new() -> *mut Tree {
    Box::into_raw(Box::new(Tree { nodes: Vec::new(), alive: 0, last_error: 0 }))
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn midland_ui_tree_free(t: *mut Tree) {
    if !t.is_null() {
        drop(unsafe { Box::from_raw(t) });
    }
}

/// Aplica un lote. Devuelve cuántas operaciones aplicó, o `-(i + 1)` si falló la operación `i`
/// (las anteriores quedan aplicadas; el código, en `midland_ui_last_error`).
#[unsafe(no_mangle)]
pub unsafe extern "C" fn midland_ui_apply(t: *mut Tree, ops: *const u32, n_ops: usize, text: *const u8, text_len: usize) -> i64 {
    let (o, tx) = unsafe { slices(ops, n_ops, text, text_len) };
    unsafe { &mut *t }.apply(o, tx)
}

/// El piso: aplica el mismo lote `reps` veces sin volver a cruzar. Devuelve el último resultado.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn midland_ui_apply_repeat(
    t: *mut Tree, ops: *const u32, n_ops: usize, text: *const u8, text_len: usize, reps: usize,
) -> i64 {
    let (o, tx) = unsafe { slices(ops, n_ops, text, text_len) };
    let tree = unsafe { &mut *t };
    let mut r = 0;
    for _ in 0..reps {
        r = core::hint::black_box(&mut *tree).apply(core::hint::black_box(o), tx);
    }
    r
}

/// Un cambio por llamada: lo mismo que `OP_SET_F32`. 0 o el código de error.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn midland_ui_set_f32(t: *mut Tree, id: u32, prop: u32, value: f32) -> u32 {
    match unsafe { &mut *t }.op(&[OP_SET_F32, id, prop, value.to_bits()], &[]) {
        Ok(()) => 0,
        Err(e) => e,
    }
}

/// El cruce solo.
#[unsafe(no_mangle)]
#[inline(never)]
pub extern "C" fn midland_ui_noop(x: u32) -> u32 {
    core::hint::black_box(x)
}

// Consultas, para que la prueba verifique lo que quedó del lado de Rust.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn midland_ui_last_error(t: *const Tree) -> u32 {
    unsafe { &*t }.last_error
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn midland_ui_node_count(t: *const Tree) -> u32 {
    unsafe { &*t }.alive
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn midland_ui_child_count(t: *const Tree, id: u32) -> i64 {
    match unsafe { &*t }.nodes.get(id as usize) {
        Some(n) if n.alive => n.children.len() as i64,
        _ => -1,
    }
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn midland_ui_prop(t: *const Tree, id: u32, prop: u32) -> f32 {
    match unsafe { &*t }.nodes.get(id as usize) {
        Some(n) if n.alive && prop < 8 => n.props[prop as usize],
        _ => f32::NAN,
    }
}
/// El largo en bytes del texto del nodo, o -1.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn midland_ui_text_len(t: *const Tree, id: u32) -> i64 {
    match unsafe { &*t }.nodes.get(id as usize) {
        Some(n) if n.alive => n.text.len() as i64,
        _ => -1,
    }
}
