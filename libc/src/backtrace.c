// backtrace y backtrace_symbols sobre el _Unwind_Backtrace de libunwind (LLVM): lee .eh_frame, así que no depende de
// que se haya compilado con frame pointer.
//
// backtrace_symbols da sólo la dirección, "[0x…]", que es lo que da glibc para un ejecutable sin símbolos dinámicos.
// Todo binario de Midland es estático y no tiene tabla de símbolos en memoria: el nombre se busca afuera, con
// llvm-symbolizer.

#include <execinfo.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unwind.h>

struct trace {
  void **out;
  int n, max;
  bool skipped;
};

static _Unwind_Reason_Code step(struct _Unwind_Context *ctx, void *arg) {
  struct trace *t = arg;
  if (!t->skipped) { // el primer marco es backtrace misma
    t->skipped = true;
    return _URC_NO_REASON;
  }
  uintptr_t ip = _Unwind_GetIP(ctx);
  if (t->n == t->max || ip == 0)
    return _URC_END_OF_STACK;
  t->out[t->n++] = (void *)ip;
  return _URC_NO_REASON;
}

[[gnu::noinline]] int backtrace(void **out, int max) {
  struct trace t = {.out = out, .max = max};
  if (max > 0)
    _Unwind_Backtrace(step, &t);
  return t.n;
}

char **backtrace_symbols(void *const *addr, int n) {
  enum { TEXT = sizeof "[0x0123456789abcdef]" };
  if (n < 0)
    n = 0;
  char **v = malloc((size_t)n * (sizeof *v + TEXT) + 1);
  if (v == nullptr)
    return nullptr;
  char *text = (char *)(v + n);
  for (int i = 0; i < n; i++, text += TEXT) {
    v[i] = text;
    snprintf(text, TEXT, "[0x%lx]", (unsigned long)(uintptr_t)addr[i]);
  }
  return v;
}
