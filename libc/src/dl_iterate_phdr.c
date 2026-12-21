// dl_iterate_phdr para un ejecutable estático: hay un solo objeto cargado, el propio binario.
//
// El kernel ya dice dónde están sus program headers: AT_PHDR y AT_PHNUM en el auxv
// (fs/binfmt_elf.c, create_elf_tables). El load bias sale de comparar AT_PHDR con el p_vaddr del
// PT_PHDR; sin PT_PHDR (no-PIE) es 0.
//
// Límite: dlpi_tls_data queda en nullptr. Sólo lo usa quien necesita el bloque TLS de cada
// thread; libunwind y la lectura del build-id no.

#include <dlfcn.h>
#include <link.h>
#include <stdint.h>
#include <sys/auxv.h>

int dl_iterate_phdr(__dl_iterate_phdr_callback_t callback, void *data) {
  const ElfW(Phdr) *phdr = (const ElfW(Phdr) *)getauxval(AT_PHDR);
  size_t phnum = getauxval(AT_PHNUM);

  ElfW(Addr) base = 0;
  size_t tls_modid = 0;
  for (size_t i = 0; i < phnum; i++) {
    if (phdr[i].p_type == PT_PHDR)
      base = (ElfW(Addr))phdr - phdr[i].p_vaddr;
    else if (phdr[i].p_type == PT_TLS)
      tls_modid = 1;
  }

  struct dl_phdr_info info = {
      .dlpi_addr = base,
      .dlpi_name = "",
      .dlpi_phdr = phdr,
      .dlpi_phnum = (ElfW(Half))phnum,
      .dlpi_adds = 1,
      .dlpi_subs = 0,
      .dlpi_tls_modid = tls_modid,
      .dlpi_tls_data = nullptr,
  };
  return callback(&info, sizeof info, data);
}

// dladdr para un estático. La de LLVM libc 22.1.8 es un stub que devuelve -1: distinto de 0 es
// "éxito" para dladdr, así que el que llama usa un Dl_info sin llenar. Mesa la usa para leer el
// build-id del driver (util/build_id.c) y, con el stub, no puede crear el UUID de la cache.
//
// Hay un solo objeto: si la dirección cae en uno de sus PT_LOAD, dli_fname es la ruta con la que
// se ejecutó (AT_EXECFN del auxv) y dli_fbase el inicio del primer PT_LOAD, como en glibc. No
// hay tabla de símbolos dinámica: dli_sname y dli_saddr quedan en nullptr, que POSIX permite.

struct dladdr_query {
  uintptr_t addr;
  Dl_info *info;
  bool found;
};

static int dladdr_visit(struct dl_phdr_info *info, [[maybe_unused]] size_t size, void *data) {
  struct dladdr_query *q = data;
  void *base = nullptr;
  for (size_t i = 0; i < info->dlpi_phnum; i++) {
    const ElfW(Phdr) *p = &info->dlpi_phdr[i];
    if (p->p_type != PT_LOAD)
      continue;
    uintptr_t start = info->dlpi_addr + p->p_vaddr;
    if (base == nullptr)
      base = (void *)start;
    if (q->addr >= start && q->addr < start + p->p_memsz)
      q->found = true;
  }
  if (q->found) {
    const char *path = (const char *)getauxval(AT_EXECFN);
    *q->info = (Dl_info){.dli_fname = path != nullptr ? path : "", .dli_fbase = base,
                         .dli_sname = nullptr, .dli_saddr = nullptr};
  }
  return q->found;
}

int dladdr(const void *restrict addr, Dl_info *restrict info) {
  struct dladdr_query q = {.addr = (uintptr_t)addr, .info = info, .found = false};
  dl_iterate_phdr(dladdr_visit, &q);
  return q.found ? 1 : 0;
}
