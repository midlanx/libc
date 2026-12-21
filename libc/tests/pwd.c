// getpwuid_r: el usuario actual está en /etc/passwd, un buffer chico da ERANGE, un uid que no
// existe da "no encontrado" sin error.

#include <errno.h>
#include <pwd.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                        \
    }                                                                  \
  } while (0)

int main(void) {
  struct passwd pw, *res;
  char buf[1024];

  CHECK(getpwuid_r(0, &pw, buf, sizeof buf, &res) == 0);
  CHECK(res == &pw);
  CHECK(strcmp(pw.pw_name, "root") == 0);
  CHECK(pw.pw_uid == 0);
  CHECK(pw.pw_dir[0] == '/');

  char tiny[4];
  CHECK(getpwuid_r(0, &pw, tiny, sizeof tiny, &res) == ERANGE);
  CHECK(res == nullptr);

  CHECK(getpwuid_r(4'000'000'000u, &pw, buf, sizeof buf, &res) == 0);
  CHECK(res == nullptr);

  uid_t me = getuid();
  if (getpwuid_r(me, &pw, buf, sizeof buf, &res) == 0 && res != nullptr)
    printf("pwd: uid %u es %s, home %s\n", (unsigned)me, pw.pw_name, pw.pw_dir);
  else
    printf("pwd: uid %u no está en /etc/passwd (válido: sin NSS)\n", (unsigned)me);
  return 0;
}
