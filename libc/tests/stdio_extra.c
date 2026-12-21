// open_memstream, popen/pclose, system y syslog.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <syslog.h>

#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                        \
    }                                                                  \
  } while (0)

int main(void) {
  // open_memstream: crece, termina en '\0', *size es la posición.
  char *buf = nullptr;
  size_t size = 0;
  FILE *m = open_memstream(&buf, &size);
  CHECK(m != nullptr);
  CHECK(buf != nullptr && size == 0);
  for (int i = 0; i < 1000; i++)
    fprintf(m, "%d,", i);
  CHECK(fflush(m) == 0);
  CHECK(size == strlen(buf));
  CHECK(strncmp(buf, "0,1,2,", 6) == 0);
  CHECK(fseek(m, 0, SEEK_SET) == 0);
  fputs("XY", m);
  CHECK(fclose(m) == 0);
  CHECK(size == 2);
  CHECK(strncmp(buf, "XY1,2,", 6) == 0);  // sobrescribió; lo de atrás sigue en el buffer
  free(buf);

  // popen lectura y escritura; pclose devuelve el estado del hijo.
  FILE *p = popen("echo hola; exit 3", "r");
  CHECK(p != nullptr);
  char line[64];
  CHECK(fgets(line, sizeof line, p) != nullptr);
  CHECK(strcmp(line, "hola\n") == 0);
  int st = pclose(p);
  CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 3);

  p = popen("read x; test \"$x\" = midland", "w");
  CHECK(p != nullptr);
  fputs("midland\n", p);
  st = pclose(p);
  CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0);

  // system
  CHECK(system(nullptr) != 0);
  st = system("exit 7");
  CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 7);

  // syslog: sin /dev/log (sandbox) no puede fallar ni cambiar errno.
  openlog("midland-test", LOG_PID, LOG_USER);
  syslog(LOG_INFO, "prueba de syslog %d", 42);
  closelog();

  printf("stdio_extra: open_memstream, popen/pclose, system, syslog\n");
  return 0;
}
