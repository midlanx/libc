// __progname, program_invocation_name y program_invocation_short_name: el nombre con el que se
// ejecutó el programa, como variables globales (glibc y BSD). LLVM libc 22.1.8 no las tiene. Las
// lee el runtime de Swift (runtime/LibPrespecialized.cpp) y libdispatch (init.c).
//
// Se llenan antes de main con un constructor, desde AT_EXECFN del auxv: la ruta que el kernel
// recibió en execve (igual que dladdr, src/dl_iterate_phdr.c). glibc usa argv[0]; con execve
// normal es lo mismo, y AT_EXECFN no depende de que alguien haya tocado argv.
#include <errno.h>
#include <string.h>
#include <sys/auxv.h>

static char empty[] = "";
char *program_invocation_name = empty;
char *program_invocation_short_name = empty;
char *__progname = empty;

[[gnu::constructor]] static void progname_init(void) {
  char *path = (char *)getauxval(AT_EXECFN);
  if (path == nullptr)
    return;
  char *slash = strrchr(path, '/');
  program_invocation_name = path;
  program_invocation_short_name = __progname = slash ? slash + 1 : path;
}
