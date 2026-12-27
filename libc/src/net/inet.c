// inet_pton e inet_ntop: direcciones IPv4 e IPv6 en texto (RFC 4291 §2.2; al escribir, la forma única de RFC 5952).

#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

const struct in6_addr in6addr_any = IN6ADDR_ANY_INIT;
const struct in6_addr in6addr_loopback = IN6ADDR_LOOPBACK_INIT;

// Exactamente a.b.c.d, en decimal y sin ceros a la izquierda ("010" es 8 para unos y 10 para otros).
static bool parse4(const char *s, uint8_t out[static 4]) {
  for (int i = 0; i < 4; i++) {
    if (i > 0 && *s++ != '.')
      return false;
    if (*s < '0' || *s > '9' || (*s == '0' && s[1] >= '0' && s[1] <= '9'))
      return false;
    int v = 0;
    for (; *s >= '0' && *s <= '9'; s++)
      if ((v = v * 10 + (*s - '0')) > 255)
        return false;
    out[i] = (uint8_t)v;
  }
  return *s == '\0';
}

static int hex(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  return c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

static bool parse6(const char *s, uint8_t out[static 16]) {
  uint8_t b[16] = {};
  int n = 0, gap = -1; // gap: dónde estaba el "::"
  if (s[0] == ':') {
    if (s[1] != ':')
      return false;
    s++; // el primer ':' lo consume el "::" de abajo
  }
  while (*s != '\0') {
    if (*s == ':') { // segundo ':' seguido
      if (gap >= 0)
        return false;
      gap = n;
      if (*++s == '\0')
        break;
    }
    if (n == 16)
      return false;
    const char *group = s;
    int v = 0, digits = 0;
    for (int d; (d = hex(*s)) >= 0; s++, digits++)
      if (digits == 4)
        return false;
      else
        v = v << 4 | d;
    if (digits == 0)
      return false;
    if (*s == '.') { // los últimos 4 bytes, como IPv4
      if (n > 12 || !parse4(group, b + n))
        return false;
      n += 4;
      break;
    }
    b[n++] = (uint8_t)(v >> 8);
    b[n++] = (uint8_t)v;
    if (*s == ':') {
      if (*++s == '\0') // termina en un ':' solo
        return false;
    } else if (*s != '\0') {
      return false;
    }
  }
  if (gap >= 0) {
    if (n == 16) // "::" tiene que representar al menos un grupo
      return false;
    memmove(b + 16 - (n - gap), b + gap, (size_t)(n - gap));
    memset(b + gap, 0, (size_t)(16 - n));
  } else if (n != 16) {
    return false;
  }
  memcpy(out, b, 16);
  return true;
}

int inet_pton(int family, const char *restrict text, void *restrict out) {
  uint8_t b[16];
  if (family != AF_INET && family != AF_INET6) {
    errno = EAFNOSUPPORT;
    return -1;
  }
  if (family == AF_INET ? !parse4(text, b) : !parse6(text, b))
    return 0;
  memcpy(out, b, family == AF_INET ? 4 : 16);
  return 1;
}

const char *inet_ntop(int family, const void *restrict addr, char *restrict out, socklen_t size) {
  const uint8_t *b = addr;
  char text[INET6_ADDRSTRLEN];
  int len = 0;
  if (family == AF_INET) {
    len = snprintf(text, sizeof text, "%d.%d.%d.%d", b[0], b[1], b[2], b[3]);
  } else if (family == AF_INET6) {
    static const uint8_t mapped[12] = {[10] = 0xff, [11] = 0xff};
    bool v4 = memcmp(b, mapped, sizeof mapped) == 0;
    int groups = v4 ? 6 : 8, best = -1, best_len = 1; // una corrida de un solo cero no se abrevia
    for (int i = 0; i < groups; i++) {
      int n = 0;
      while (i + n < groups && b[2 * (i + n)] == 0 && b[2 * (i + n) + 1] == 0)
        n++;
      if (n > best_len) {
        best = i;
        best_len = n;
      }
      i += n;
    }
    for (int i = 0; i < groups; i++) {
      if (i == best) {
        text[len++] = ':';
        i += best_len - 1;
        if (i == groups - 1)
          text[len++] = ':';
        continue;
      }
      len += snprintf(text + len, sizeof text - (size_t)len, "%s%x", i > 0 ? ":" : "", b[2 * i] << 8 | b[2 * i + 1]);
    }
    if (v4)
      len += snprintf(text + len, sizeof text - (size_t)len, ":%d.%d.%d.%d", b[12], b[13], b[14], b[15]);
    text[len] = '\0';
  } else {
    errno = EAFNOSUPPORT;
    return nullptr;
  }
  if ((socklen_t)len >= size) {
    errno = ENOSPC;
    return nullptr;
  }
  return memcpy(out, text, (size_t)len + 1);
}
