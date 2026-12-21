// RFC 0003 §5, PoC 4: el lado C del corte entre Swift y Rust (rust/tests/swift_ffi/src/lib.rs).
// Más lo que la prueba le pide a C: el reloj, la salida sin stdio y exit.
#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct MidlandUITree MidlandUITree;

enum {
  MIDLAND_UI_OP_CREATE = 1,    // id, kind
  MIDLAND_UI_OP_SET_F32 = 2,   // id, prop (0..8), bits del float
  MIDLAND_UI_OP_SET_COLOR = 3, // id, rgba
  MIDLAND_UI_OP_INSERT = 4,    // padre, hijo (al final)
  MIDLAND_UI_OP_REMOVE = 5,    // id
  MIDLAND_UI_OP_SET_TEXT = 6,  // id, offset, largo (en los bytes de texto)
};
enum {
  MIDLAND_UI_ERR_ID = 1,
  MIDLAND_UI_ERR_OP = 2,
  MIDLAND_UI_ERR_PROP = 3,
  MIDLAND_UI_ERR_TEXT = 4,
  MIDLAND_UI_ERR_TREE = 5,
};

MidlandUITree *midland_ui_tree_new(void);
void midland_ui_tree_free(MidlandUITree *t);
// Lote: n_ops operaciones de 4 palabras. Devuelve las aplicadas, o -(i + 1) si falló la i.
int64_t midland_ui_apply(MidlandUITree *t, const uint32_t *ops, size_t n_ops, const uint8_t *text, size_t text_len);
int64_t midland_ui_apply_repeat(MidlandUITree *t, const uint32_t *ops, size_t n_ops, const uint8_t *text,
                                size_t text_len, size_t reps);
uint32_t midland_ui_set_f32(MidlandUITree *t, uint32_t id, uint32_t prop, float value);
uint32_t midland_ui_noop(uint32_t x);
uint32_t midland_ui_last_error(const MidlandUITree *t);
uint32_t midland_ui_node_count(const MidlandUITree *t);
int64_t midland_ui_child_count(const MidlandUITree *t, uint32_t id);
float midland_ui_prop(const MidlandUITree *t, uint32_t id, uint32_t prop);
int64_t midland_ui_text_len(const MidlandUITree *t, uint32_t id);

// helper.c
void midland_say(const char *s);
unsigned long long midland_now_ns(void);
_Noreturn void midland_exit(int code);
