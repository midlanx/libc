// getpwnam_r, getpwuid, getpwnam, getgrgid_r y getgrnam_r sobre /etc/passwd y /etc/group. getpwuid_r: pwd.c.

#include <grp.h>
#include <pwd.h>
#include <stdint.h>
#include <threads.h>
#include <unistd.h>

#include "check.h"

static int other_thread(void *root) {
  struct passwd *p = getpwuid(0);
  return p != nullptr && p != root && strcmp(p->pw_name, "root") == 0;
}

int main(void) {
  struct passwd pw, *res;
  char buf[4096];
  CHECK(getpwnam_r("root", &pw, buf, sizeof buf, &res) == 0 && res == &pw && pw.pw_uid == 0 && pw.pw_dir[0] == '/');
  CHECK(getpwnam_r("no-hay-tal-usuario", &pw, buf, sizeof buf, &res) == 0 && res == nullptr);
  CHECK(getpwnam_r("roo", &pw, buf, sizeof buf, &res) == 0 && res == nullptr); // no por prefijo
  CHECK(getpwnam_r("root", &pw, buf, 6, &res) == ERANGE && res == nullptr);

  struct passwd *p = getpwuid(0);
  CHECK(p != nullptr && strcmp(p->pw_name, "root") == 0);
  CHECK(getpwnam("root") == p && p->pw_gid == 0);
  CHECK(getpwnam("no-hay-tal-usuario") == nullptr && errno == 0);
  CHECK(getpwuid(4'000'000'000u) == nullptr && errno == 0);
  p = getpwuid(0);
  thrd_t t;
  int ok = 0;
  CHECK(thrd_create(&t, other_thread, p) == thrd_success && thrd_join(t, &ok) == thrd_success && ok == 1);

  struct group gr, *g;
  CHECK(getgrgid_r(0, &gr, buf, sizeof buf, &g) == 0 && g == &gr && strcmp(gr.gr_name, "root") == 0);
  CHECK(gr.gr_mem != nullptr);
  CHECK(getgrnam_r("root", &gr, buf, sizeof buf, &g) == 0 && g == &gr && gr.gr_gid == 0);
  CHECK(getgrnam_r("no-hay-tal-grupo", &gr, buf, sizeof buf, &g) == 0 && g == nullptr);
  CHECK(getgrgid_r(0, &gr, buf, 4, &g) == ERANGE && g == nullptr);
  CHECK(getgrgid_r(0, &gr, buf + 1, sizeof buf - 1, &g) == 0 && (uintptr_t)gr.gr_mem % alignof(char *) == 0);

  // Los miembros, contra el archivo leído a mano.
  FILE *f = fopen("/etc/group", "r");
  char line[4096];
  int groups = 0, members = 0;
  while (f != nullptr && fgets(line, sizeof line, f) != nullptr) {
    line[strcspn(line, "\n")] = '\0';
    char *name = line, *list = strrchr(line, ':');
    if (list == nullptr)
      continue;
    list++;
    name[strcspn(name, ":")] = '\0';
    CHECK(getgrnam_r(name, &gr, buf, sizeof buf, &g) == 0 && g != nullptr);
    if (g == nullptr)
      continue;
    char joined[4096] = "";
    for (char **m = gr.gr_mem; *m != nullptr; m++, members++) {
      if (m != gr.gr_mem)
        strcat(joined, ",");
      strcat(joined, *m);
    }
    CHECK(strcmp(joined, list) == 0);
    groups++;
  }
  if (f != nullptr)
    fclose(f);
  printf("users: %d grupos, %d miembros\n", groups, members);
  CHECK(groups > 0);
  FINISH("users");
}
