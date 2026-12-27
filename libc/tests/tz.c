// tzset, tzname, timezone, daylight, localtime[_r], gmtime[_r], mktime, timegm, ctime y strftime con zona, contra
// tz_table.h (el zoneinfo de Python). Sale con 77 si no está /usr/share/zoneinfo.

#include <limits.h>
#include <stdlib.h>
#include <threads.h>
#include <time.h>
#include <unistd.h>

#include "check.h"
#include "tz_table.h"

static void zone(const char *tz) {
  setenv("TZ", tz, 1);
  tzset();
}

static int hammer(void *) {
  int bad = 0;
  for (int i = 0; i < 20'000; i++) {
    time_t t = 1'700'000'000 + i * 3600;
    struct tm tm;
    if (localtime_r(&t, &tm) == nullptr || t != timegm(&(struct tm){.tm_year = tm.tm_year, .tm_mon = tm.tm_mon,
                                                      .tm_mday = tm.tm_mday, .tm_hour = tm.tm_hour, .tm_min = tm.tm_min,
                                                      .tm_sec = tm.tm_sec}) - tm.tm_gmtoff)
      bad++;
    if (i % 1000 == 0)
      tzset();
  }
  return bad;
}

int main(void) {
  // Reglas POSIX, sin archivos.
  struct tm tm;
  char text[64];
  time_t t = 1'720'000'000; // 2024-07-03 09:46:40 UTC
  zone("CET-1CEST,M3.5.0,M10.5.0/3");
  CHECK(strcmp(tzname[0], "CET") == 0 && strcmp(tzname[1], "CEST") == 0 && timezone == -3600 && daylight == 1);
  CHECK(localtime_r(&t, &tm) == &tm && tm.tm_hour == 11 && tm.tm_isdst == 1 && tm.tm_gmtoff == 7200);
  CHECK(strcmp(tm.tm_zone, "CEST") == 0);
  CHECK(strftime(text, sizeof text, "%Y-%m-%d %H:%M:%S %z %Z %s", &tm) > 0 &&
        strcmp(text, "2024-07-03 11:46:40 +0200 CEST 1720000000") == 0);
  CHECK(strcmp(ctime(&t), "Wed Jul  3 11:46:40 2024\n") == 0);
  zone("<-0330>3:30<-0230>,M3.2.0,M11.1.0");
  CHECK(localtime_r(&t, &tm) != nullptr && tm.tm_gmtoff == -9000 && strcmp(tm.tm_zone, "-0230") == 0);
  CHECK(strftime(text, sizeof text, "%z", &tm) > 0 && strcmp(text, "-0230") == 0);
  zone("AEST-10AEDT,M10.1.0,M4.1.0/3"); // hemisferio sur: el verano cruza el año
  CHECK(localtime_r(&t, &tm) != nullptr && tm.tm_isdst == 0 && tm.tm_gmtoff == 36000);
  CHECK(localtime_r(&(time_t){1'704'067'200}, &tm) != nullptr && tm.tm_isdst == 1 && tm.tm_gmtoff == 39600);
  zone("XXX4YYY,J60,300"); // J60 es siempre el 1 de marzo; 300, contando el 29 de febrero
  CHECK(localtime_r(&(time_t){1'709'272'800}, &tm) != nullptr && tm.tm_isdst == 1);      // 2024-03-01 02:00 → 03:00
  CHECK(localtime_r(&(time_t){1'709'272'799}, &tm) != nullptr && tm.tm_isdst == 0);
  // Un TZ que no se entiende es UTC, igual que vacío.
  for (int i = 0; i < 4; i++) {
    zone((const char *[]){"", "No/Existe", "A1", "../../../etc/passwd"}[i]);
    CHECK(localtime_r(&t, &tm) != nullptr && tm.tm_gmtoff == 0 && strcmp(tm.tm_zone, "UTC") == 0 && timezone == 0);
  }

  // gmtime, timegm y los bordes del calendario.
  zone("CET-1CEST,M3.5.0,M10.5.0/3");
  CHECK(gmtime_r(&t, &tm) != nullptr && tm.tm_hour == 9 && tm.tm_gmtoff == 0 && strcmp(tm.tm_zone, "UTC") == 0);
  static const struct { long long t; int y, m, d, wday, yday; } dates[] = {
      {0, 1970, 1, 1, 4, 0},          {-1, 1969, 12, 31, 3, 364},        {951'782'400, 2000, 2, 29, 2, 59},
      {4'107'542'400, 2100, 3, 1, 1, 59}, {-62'135'596'800, 1, 1, 1, 1, 0}, {-62'167'219'200, 0, 1, 1, 6, 0},
      {-62'167'219'201, -1, 12, 31, 5, 364}, {253'402'300'799, 9999, 12, 31, 5, 364}};
  for (size_t i = 0; i < sizeof dates / sizeof dates[0]; i++) {
    time_t d = dates[i].t;
    CHECK(gmtime_r(&d, &tm) != nullptr && tm.tm_year + 1900 == dates[i].y && tm.tm_mon + 1 == dates[i].m &&
          tm.tm_mday == dates[i].d && tm.tm_wday == dates[i].wday && tm.tm_yday == dates[i].yday);
    CHECK(timegm(&tm) == d);
  }
  CHECK(gmtime_r(&(time_t){LONG_MAX}, &tm) == nullptr && errno == EOVERFLOW);
  CHECK(localtime_r(&(time_t){LONG_MIN}, &tm) == nullptr && errno == EOVERFLOW);
  time_t last = 67'768'036'191'676'799; // el último segundo del año INT_MAX + 1900
  CHECK(gmtime_r(&last, &tm) != nullptr && tm.tm_year == INT_MAX && timegm(&tm) == last);
  tm = (struct tm){.tm_year = 124, .tm_mon = 14, .tm_mday = -3, .tm_hour = 25, .tm_isdst = -1};
  CHECK(timegm(&tm) == 1'740'531'600 && tm.tm_year == 125 && tm.tm_mon == 1 && tm.tm_mday == 26 && tm.tm_hour == 1);

  // mktime: la hora que se repite (con isdst elige), la que no existe, y la normal.
  tm = (struct tm){.tm_year = 124, .tm_mon = 9, .tm_mday = 27, .tm_hour = 2, .tm_min = 30, .tm_isdst = 1};
  CHECK(mktime(&tm) == 1'729'989'000 && tm.tm_isdst == 1);
  tm = (struct tm){.tm_year = 124, .tm_mon = 9, .tm_mday = 27, .tm_hour = 2, .tm_min = 30, .tm_isdst = 0};
  CHECK(mktime(&tm) == 1'729'992'600 && tm.tm_isdst == 0);
  tm = (struct tm){.tm_year = 124, .tm_mon = 2, .tm_mday = 31, .tm_hour = 2, .tm_min = 30, .tm_isdst = -1};
  CHECK(mktime(&tm) == 1'711'848'600 && tm.tm_hour == 3 && tm.tm_isdst == 1);
  tm = (struct tm){.tm_year = 124, .tm_mon = 6, .tm_mday = 3, .tm_hour = 11, .tm_isdst = 0}; // julio "en invierno"
  CHECK(mktime(&tm) == 1'720'000'800 && tm.tm_hour == 12 && tm.tm_isdst == 1);

  if (access("/usr/share/zoneinfo/Europe/Madrid", R_OK) != 0) {
    printf("SKIP: sin /usr/share/zoneinfo no se probaron los archivos\n");
    return fails != 0 ? 1 : 77;
  }
  int n = 0, round_trip = 0;
  for (size_t i = 0; i < sizeof tz_cases / sizeof tz_cases[0]; i++, n++) {
    const struct tz_case *c = &tz_cases[i];
    setenv("TZ", c->zone, 1);
    time_t at = c->t;
    struct tm *l = localtime(&at); // localtime relee TZ sola
    bool ok = l != nullptr && l->tm_year + 1900 == c->year && l->tm_mon + 1 == c->mon && l->tm_mday == c->day &&
              l->tm_hour == c->hour && l->tm_min == c->min && l->tm_sec == c->sec && l->tm_wday == c->wday &&
              l->tm_yday == c->yday && l->tm_gmtoff == c->offset && strcmp(l->tm_zone, c->name) == 0;
    // Dublín: su invierno es el horario "de verano" negativo; Python y tzcode lo marcan distinto según cómo se armó el
    // archivo. Marruecos, igual.
    if (strcmp(c->zone, "Europe/Dublin") != 0 && strcmp(c->zone, "Africa/Casablanca") != 0)
      ok &= l->tm_isdst == c->dst;
    if (!ok && fails++ < 10)
      printf("FALLA %s %lld: %d-%d-%d %d:%d:%d %ld %s dst=%d\n", c->zone, c->t, l->tm_year + 1900, l->tm_mon + 1,
             l->tm_mday, l->tm_hour, l->tm_min, l->tm_sec, l->tm_gmtoff, l->tm_zone, l->tm_isdst);
    struct tm back = *l;
    round_trip += mktime(&back) == at;
  }
  printf("tz: %d casos de 12 zonas; mktime vuelve al mismo instante en %d\n", n, round_trip);
  // Con tm_isdst puesto, la única duda que queda es un cambio de desfase que no cambia isdst: pocas.
  CHECK(round_trip >= n - n / 50);
  zone(":America/Bogota");
  // daylight es si la zona tuvo alguna vez horario de verano (POSIX): Colombia, en 1992.
  CHECK(timezone == 18000 && daylight == 1 && strcmp(tzname[0], "-05") == 0);
  zone("/usr/share/zoneinfo/Asia/Kolkata");
  CHECK(timezone == -19800);
  unsetenv("TZ"); // la de la máquina
  tzset();
  CHECK(localtime_r(&t, &tm) != nullptr && tm.tm_zone[0] != '\0');
  printf("tz: esta máquina: %s, %ld s\n", tm.tm_zone, tm.tm_gmtoff);

  setenv("TZ", "Europe/Madrid", 1);
  thrd_t th[4];
  for (int i = 0; i < 4; i++)
    CHECK(thrd_create(&th[i], hammer, nullptr) == thrd_success);
  for (int i = 0; i < 4; i++) {
    int bad = -1;
    CHECK(thrd_join(th[i], &bad) == thrd_success && bad == 0);
  }
  FINISH("tz");
}
