// dl_iterate_phdr en un estático: un solo objeto, y main cae dentro de uno de sus PT_LOAD.

#include <dlfcn.h>
#include <link.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

struct seen {
  int objects, loads, main_inside;
};

static int visit(struct dl_phdr_info *info, size_t size, void *data) {
  struct seen *s = data;
  s->objects++;
  if (size < sizeof *info)
    return 1;
  uintptr_t main_addr = (uintptr_t)&visit;
  for (size_t i = 0; i < info->dlpi_phnum; i++) {
    const ElfW(Phdr) *p = &info->dlpi_phdr[i];
    if (p->p_type != PT_LOAD)
      continue;
    s->loads++;
    uintptr_t start = info->dlpi_addr + p->p_vaddr;
    if (main_addr >= start && main_addr < start + p->p_memsz)
      s->main_inside = 1;
  }
  return 0;
}

int main(void) {
  struct seen s = {};
  int r = dl_iterate_phdr(visit, &s);
  if (r != 0 || s.objects != 1 || s.loads == 0 || !s.main_inside) {
    printf("FALLA: r=%d objetos=%d PT_LOAD=%d main adentro=%d\n", r, s.objects, s.loads,
           s.main_inside);
    return 1;
  }
  // dladdr: una dirección propia se encuentra, con el path del ejecutable; una ajena, no.
  Dl_info dl;
  if (dladdr((void *)&visit, &dl) != 1 || dl.dli_fbase == nullptr || dl.dli_fname == nullptr ||
      strstr(dl.dli_fname, "dl_iterate_phdr") == nullptr) {
    printf("FALLA: dladdr de una función propia\n");
    return 1;
  }
  if (dladdr((void *)0x10, &dl) != 0) {
    printf("FALLA: dladdr de una dirección fuera del binario dijo que la encontró\n");
    return 1;
  }
  printf("dl_iterate_phdr: 1 objeto, %d PT_LOAD, el código propio está adentro; dladdr: %s\n",
         s.loads, dl.dli_fname);
  return 0;
}
