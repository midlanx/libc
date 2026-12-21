// __progname y program_invocation_*: el nombre del ejecutable, desde AT_EXECFN.
#include <stdio.h>
#include <string.h>

extern char *__progname, *program_invocation_name, *program_invocation_short_name;

int main(int argc, char **argv) {
  (void)argc;
  const char *base = strrchr(argv[0], '/');
  base = base ? base + 1 : argv[0];
  if (strcmp(__progname, base) != 0 || strcmp(program_invocation_short_name, base) != 0) {
    printf("FALLA: __progname \"%s\", short \"%s\", esperaba \"%s\"\n", __progname,
           program_invocation_short_name, base);
    return 1;
  }
  const char *full = program_invocation_name;
  size_t lf = strlen(full), lb = strlen(base);
  if (lf < lb || strcmp(full + lf - lb, base) != 0) {
    printf("FALLA: program_invocation_name \"%s\" no termina en \"%s\"\n", full, base);
    return 1;
  }
  printf("progname: \"%s\" (%s)\n", __progname, program_invocation_name);
  return 0;
}
