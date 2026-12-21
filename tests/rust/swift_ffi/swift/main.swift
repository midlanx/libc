// RFC 0003 §5, PoC 4: cuánto cuesta mandar de Swift a Rust un lote de cambios del árbol de nodos
// (rust/tests/swift_ffi). Sólo mide: no es midland-ui ni midland-ui-rs.
//
// Swift codifica los cambios en un arreglo de operaciones de 4 palabras (más los bytes de los
// textos) y los manda en una sola llamada; Rust los valida y los aplica a un árbol retenido. Se
// compara con un cambio por llamada, con el cruce solo y con aplicar sin cruzar (el piso).
// Sin print (stdio): las líneas salen por midland_say.
import MidlandFFI

func say(_ s: String) { s.withCString { midland_say($0) } }
var fails = 0
func check(_ ok: Bool, _ what: String) {
  if !ok { fails += 1 }
  say((ok ? "ok     " : "FALLA  ") + what)
}
func fmt(_ x: Double) -> String { "\((x * 100).rounded() / 100)" }

/// Un lote de cambios: lo que el diff de midland-ui le mandaría al motor.
struct Batch {
  var words: [UInt32] = []
  var text: [UInt8] = []
  var count: Int { words.count / 4 }
  mutating func reset() { words.removeAll(keepingCapacity: true); text.removeAll(keepingCapacity: true) }
  @inline(__always) mutating func op(_ o: UInt32, _ id: UInt32, _ a: UInt32, _ b: UInt32) {
    words.append(o); words.append(id); words.append(a); words.append(b)
  }
  mutating func create(_ id: UInt32, kind: UInt32) { op(UInt32(MIDLAND_UI_OP_CREATE), id, kind, 0) }
  mutating func setF32(_ id: UInt32, _ prop: UInt32, _ v: Float) { op(UInt32(MIDLAND_UI_OP_SET_F32), id, prop, v.bitPattern) }
  mutating func setColor(_ id: UInt32, _ rgba: UInt32) { op(UInt32(MIDLAND_UI_OP_SET_COLOR), id, rgba, 0) }
  mutating func insert(_ parent: UInt32, _ child: UInt32) { op(UInt32(MIDLAND_UI_OP_INSERT), parent, child, 0) }
  mutating func remove(_ id: UInt32) { op(UInt32(MIDLAND_UI_OP_REMOVE), id, 0, 0) }
  mutating func setText(_ id: UInt32, _ s: String) {
    let off = UInt32(text.count)
    text.append(contentsOf: s.utf8)
    op(UInt32(MIDLAND_UI_OP_SET_TEXT), id, off, UInt32(text.count) - off)
  }
  /// Una sola llamada para todo el lote.
  func send(_ t: OpaquePointer) -> Int64 {
    words.withUnsafeBufferPointer { w in
      text.withUnsafeBufferPointer { tx in midland_ui_apply(t, w.baseAddress, count, tx.baseAddress, tx.count) }
    }
  }
}

let tree = midland_ui_tree_new()!
var b = Batch()

// ── 1. Lo que llega del otro lado ──
// El montaje: la raíz (0) y 1000 hijos con frame (4 props) y color, en un lote.
b.create(0, kind: 1)
for i in 1...1000 as ClosedRange<UInt32> {
  b.create(i, kind: 2)
  b.insert(0, i)
  b.setF32(i, 0, Float(i))
  b.setF32(i, 1, Float(i) * 2)
  b.setF32(i, 2, 100)
  b.setF32(i, 3, 20)
  b.setColor(i, 0xff00_00ff)
}
let mountOps = b.count
var r = b.send(tree)
check(r == Int64(mountOps) && midland_ui_node_count(tree) == 1001 && midland_ui_child_count(tree, 0) == 1000,
      "montaje: \(mountOps) operaciones en un lote → 1001 nodos, 1000 hijos de la raíz (\(r))")
check(midland_ui_prop(tree, 500, 1) == 1000, "el nodo 500 tiene y = 1000 del lado de Rust (\(midland_ui_prop(tree, 500, 1)))")
b.reset()
b.setText(7, "mar 17 nov 7:25")
b.setText(8, "Bogotá")
r = b.send(tree)
check(r == 2 && midland_ui_text_len(tree, 7) == 15 && midland_ui_text_len(tree, 8) == 7,
      "textos: 15 bytes y \"Bogotá\" en 7 bytes UTF-8 (\(midland_ui_text_len(tree, 7)), \(midland_ui_text_len(tree, 8)))")
b.reset()
b.create(2000, kind: 3)
b.insert(10, 2000)
b.remove(10)
r = b.send(tree)
check(r == 3 && midland_ui_child_count(tree, 0) == 999 && midland_ui_node_count(tree) == 1000 && midland_ui_child_count(tree, 2000) == -1,
      "sacar el nodo 10 con su hijo 2000 → 999 hijos, 1000 nodos, el 2000 ya no existe")

// ── 2. El control: lo que está mal vuelve como error, con el índice, sin romper nada ──
func expectError(_ what: String, _ wantIndex: Int64, _ wantCode: Int, _ fill: (inout Batch) -> Void) {
  b.reset()
  fill(&b)
  let r = b.send(tree)
  let code = midland_ui_last_error(tree)
  check(r == -(wantIndex + 1) && code == UInt32(wantCode), "\(what) → \(r), error \(code)")
}
expectError("op 3 sobre un id que no existe", 3, MIDLAND_UI_ERR_ID) { b in
  b.setF32(1, 0, 1); b.setF32(2, 0, 2); b.setF32(3, 0, 3); b.setF32(999_999, 0, 4)
}
check(midland_ui_prop(tree, 3, 0) == 3, "las tres operaciones de antes del error quedaron aplicadas")
expectError("operación desconocida", 0, MIDLAND_UI_ERR_OP) { b in b.op(99, 1, 0, 0) }
expectError("propiedad 8 (hay 0..7)", 0, MIDLAND_UI_ERR_PROP) { b in b.setF32(1, 8, 0) }
expectError("texto fuera del buffer", 0, MIDLAND_UI_ERR_TEXT) { b in b.op(UInt32(MIDLAND_UI_OP_SET_TEXT), 1, 0, 10) }
expectError("texto que no es UTF-8", 0, MIDLAND_UI_ERR_TEXT) { b in
  b.text = [0xff, 0xfe]; b.op(UInt32(MIDLAND_UI_OP_SET_TEXT), 1, 0, 2)
}
expectError("insertar un nodo que ya tiene padre", 0, MIDLAND_UI_ERR_TREE) { b in b.insert(0, 5) }
check(midland_ui_set_f32(tree, 999_999, 0, 1) == UInt32(MIDLAND_UI_ERR_ID), "un cambio por llamada también devuelve el error")
check(midland_ui_node_count(tree) == 1000, "después de los errores el árbol sigue con 1000 nodos")

// ── 3. Lo que cuesta ──
/// Mediana de 5 repeticiones de f, que hace `per` unidades; en ns por unidad.
func bench(_ f: () -> Void, per: Int) -> (Double, Double, Double) {
  var v: [Double] = []
  for _ in 0..<5 {
    let t0 = midland_now_ns()
    f()
    v.append(Double(midland_now_ns() - t0) / Double(per))
  }
  v.sort()
  return (v[2], v[0], v[4])
}
func report(_ name: String, _ x: (Double, Double, Double), _ unit: String = "ns") {
  say("BENCH ffi \(name)_\(unit) \(fmt(x.0)) (mín \(fmt(x.1)), máx \(fmt(x.2)))")
}
var sink: UInt32 = 0
// Los ids vivos (el 10 se sacó arriba). Cada envío de los benchmarks tiene que aplicar todas sus
// operaciones: si no, el benchmark mediría un camino de error, y eso es una falla.
let ids: [UInt32] = (1...1000).filter { $0 != 10 }.map { UInt32($0) }
var short = 0
@inline(__always) func sent(_ r: Int64, _ want: Int) { if r != Int64(want) { short += 1 }; sink &+= UInt32(truncatingIfNeeded: r) }
let calls = 10_000_000
report("cruce_solo", bench({ for i in 0..<calls { sink &+= midland_ui_noop(UInt32(truncatingIfNeeded: i)) } }, per: calls))
let perCall = 1_000_000
report("un_cambio_por_llamada", bench({
  for i in 0..<perCall {
    let e = midland_ui_set_f32(tree, ids[i % ids.count], 0, Float(i))
    if e != 0 { short += 1 }
    sink &+= e
  }
}, per: perCall))

// El lote de N cambios de propiedad (el caso de una animación o de un layout que se mueve), sobre
// nodos distintos. Tres medidas por N: todo (codificar en Swift + cruzar + aplicar), sólo cruzar y
// aplicar (el lote ya codificado), y el piso (aplicar en Rust sin cruzar, 100 veces por llamada).
for n in [1, 10, 100, 1000, 10_000] {
  let reps = max(1, 1_000_000 / n)
  let tFull = bench({
    for k in 0..<reps {
      b.reset()
      for i in 0..<n { b.setF32(ids[i % ids.count], UInt32(i % 4), Float(k)) }
      sent(b.send(tree), n)
    }
  }, per: reps * n)
  b.reset()
  for i in 0..<n { b.setF32(ids[i % ids.count], UInt32(i % 4), 1) }
  let tApply = bench({ for _ in 0..<reps { sent(b.send(tree), n) } }, per: reps * n)
  let floorReps = max(1, reps / 100)
  let tFloor = bench({
    for _ in 0..<floorReps {
      b.words.withUnsafeBufferPointer { w in sent(midland_ui_apply_repeat(tree, w.baseAddress, n, nil, 0, 100), n) }
    }
  }, per: floorReps * 100 * n)
  say("BENCH ffi lote_\(n) por_cambio_ns: todo \(fmt(tFull.0)) · cruzar+aplicar \(fmt(tApply.0)) · aplicar_sin_cruzar \(fmt(tFloor.0)) · por_lote_us: todo \(fmt(tFull.0 * Double(n) / 1000)) · cruzar+aplicar \(fmt(tApply.0 * Double(n) / 1000))")
}

// Dos lotes con forma de frame: el tick del reloj (un texto) y una actualización de 100 props + 1 texto.
let reps = 100_000
report("lote_tick_reloj_1_texto", bench({
  for k in 0..<reps { b.reset(); b.setText(7, k % 2 == 0 ? "mar 17 nov 7:25" : "mar 17 nov 7:26"); sent(b.send(tree), 1) }
}, per: reps))
report("lote_100_props_1_texto", bench({
  for k in 0..<reps {
    b.reset()
    for i in 0..<100 { b.setF32(ids[i], 0, Float(k)) }
    b.setText(7, "mar 17 nov 7:25")
    sent(b.send(tree), 101)
  }
}, per: reps))
// El montaje de 1000 nodos (7001 operaciones) en un árbol nuevo cada vez.
report("lote_montaje_1000_nodos", bench({
  for _ in 0..<100 {
    let t = midland_ui_tree_new()!
    b.reset()
    b.create(0, kind: 1)
    for i in 1...1000 as ClosedRange<UInt32> {
      b.create(i, kind: 2); b.insert(0, i)
      b.setF32(i, 0, Float(i)); b.setF32(i, 1, 0); b.setF32(i, 2, 100); b.setF32(i, 3, 20)
      b.setColor(i, 0xff00_00ff)
    }
    sent(b.send(t), 7001)
    midland_ui_tree_free(t)
  }
}, per: 100), "ns")
check(short == 0, "todos los envíos de los benchmarks aplicaron todas sus operaciones (\(short) cortos)")
say("sink \(sink)")
midland_ui_tree_free(tree)
say(fails == 0 ? "swift_ffi: OK" : "swift_ffi: \(fails) FALLAS")
midland_exit(fails == 0 ? 0 : 1)
