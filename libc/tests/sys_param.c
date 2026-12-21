// <sys/param.h>: las macros que usa libdispatch, con valores conocidos.
#include <stdio.h>
#include <sys/param.h>

int main(void) {
  static_assert(MIN(3, 7) == 3 && MAX(3, 7) == 7);
  static_assert(roundup(10, 4) == 12 && roundup(12, 4) == 12);
  static_assert(howmany(10, 4) == 3 && howmany(12, 4) == 3);
  static_assert(powerof2(64) && !powerof2(48));
  static_assert(NBBY == 8 && MAXPATHLEN >= 256);
  unsigned char bits[2] = {0, 0};
  setbit(bits, 9);
  if (!isset(bits, 9) || isset(bits, 8) || bits[1] != 2) {
    printf("FALLA: setbit/isset\n");
    return 1;
  }
  clrbit(bits, 9);
  if (!isclr(bits, 9)) {
    printf("FALLA: clrbit\n");
    return 1;
  }
  printf("sys/param.h: MIN, MAX, roundup, howmany, powerof2 y los bits ok\n");
  return 0;
}
