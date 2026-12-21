// Arnés de medición (RFC 0001 §11, pasos 2+3; no lo compila meson): corre el main de un programa
// entero desde un hilo armado como los de midland-kernel según el contrato del gancho v2. Uso: compilar
// el programa con su main renombrado a programa_main (-Dmain=programa_main en C; llvm-objcopy
// --redefine-sym main=programa_main en un .o de Swift) y enlazarlo con este archivo. Comandos exactos
// en /tmp/midland-paso23-v2.txt. Cuando entre el paso 1, lo reemplaza midland_kernel::thread::spawn (paso 5).
// Arnés del paso 2+3: corre el main de un programa entero (vk_render, async_say) desde un hilo
// armado como los de midland-kernel según el contrato del gancho v2: clone crudo, TLS con la fórmula
// de lld, %fs:0 = self, %fs:0x10 = "MIDLAND!", el canario del principal en %fs:0x28, pila de 8 MiB,
// CLEARTID, y al volver del main, el gancho midland_guest_thread_exit. El principal espera el
// CLEARTID (futex compartido) y sale con el rc del programa; NO espera una bandera que pueda no
// llegar (auditoría M2): si el hilo termina por otro camino, el principal igual ve el CLEARTID.
#define _GNU_SOURCE
#include <elf.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <linux/futex.h>
#include <linux/sched.h>

int programa_main(int argc, char **argv, char **envp);   // el main renombrado del programa

static long sc(long n, long a, long b, long c, long d, long e) { long r; register long r10 __asm__("r10") = d; register long r8 __asm__("r8") = e;
  __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8) : "rcx", "r11", "memory"); return r; }

static const Elf64_Phdr *pt_tls(void) {
  const Elf64_Phdr *ph = (const Elf64_Phdr *)getauxval(AT_PHDR); unsigned long n = getauxval(AT_PHNUM);
  for (unsigned long i = 0; i < n; i++) if (ph[i].p_type == PT_TLS) return &ph[i];
  return 0;
}
static uintptr_t armar_tls(void) {
  const Elf64_Phdr *t = pt_tls();
  size_t al = t->p_align ? t->p_align : 1, tal = al < 64 ? 64 : al;
  size_t pad = (0 - t->p_vaddr - t->p_memsz) & (al - 1);
  char *m = mmap(0, t->p_memsz + pad + 2 * tal + 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  uintptr_t tp = ((uintptr_t)m + t->p_memsz + pad + tal - 1) & ~(uintptr_t)(tal - 1);
  memcpy((void *)(tp - t->p_memsz - pad), (void *)t->p_vaddr, t->p_filesz);
  uintptr_t fs_main; __asm__("mov %%fs:0,%0" : "=r"(fs_main));
  ((uintptr_t *)tp)[0] = tp;
  ((uintptr_t *)tp)[2] = 0x4d49444c414e4421ull;
  ((uintptr_t *)tp)[5] = ((uintptr_t *)fs_main)[5];
  return tp;
}
extern void midland_guest_thread_exit(void) __attribute__((weak));

static int g_argc; static char **g_argv, **g_envp;
static volatile int resultado = -99; static volatile int ctid;
static int hilo(void *a) { (void)a;
  resultado = programa_main(g_argc, g_argv, g_envp);
  if (midland_guest_thread_exit) midland_guest_thread_exit();
  for (;;) sc(SYS_exit, 0, 0, 0, 0, 0); }

int main(int argc, char **argv, char **envp) {
  prctl(PR_SET_DUMPABLE, 0, 0, 0, 0);
  g_argc = argc; g_argv = argv; g_envp = envp;
  enum { PILA = 8 << 20 };
  char *pila = mmap(0, PILA, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
  uintptr_t tp = armar_tls();
  long fl = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD | CLONE_SYSVSEM | CLONE_SETTLS
          | CLONE_PARENT_SETTID | CLONE_CHILD_CLEARTID;
  long r; register long r10 __asm__("r10") = (long)&ctid; register long r8 __asm__("r8") = (long)tp;
  void **sp = (void **)(pila + PILA); *--sp = 0; *--sp = 0; *--sp = (void *)hilo;
  __asm__ volatile("syscall\n test %%rax,%%rax\n jnz 1f\n pop %%rax\n xor %%edi,%%edi\n call *%%rax\n ud2\n 1:"
                   : "=a"(r) : "a"(SYS_clone), "D"(fl), "S"(sp), "d"((long)&ctid), "r"(r10), "r"(r8) : "rcx", "r11", "memory");
  for (int v; (v = __atomic_load_n(&ctid, __ATOMIC_ACQUIRE)) != 0;) sc(SYS_futex, (long)&ctid, FUTEX_WAIT, v, 0, 0);
  return resultado;
}
