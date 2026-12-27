// Las piezas de la isla de la libc en las dos clases de hilo que hay además del principal (RFC 0001 §11; contrato del
// gancho v2):
//   rust: un hilo como los de Rust de midlanx-core, armado a mano: clone crudo con el TLS según el ABI de ELF
//         x86_64 (PT_TLS copiado con la fórmula de lld, %fs:0 = self, canario en %fs:0x28 copiado del
//         principal, la marca "MIDLAND!" en %fs:0x10), pila alineada, CLEARTID para el join, y al
//         terminar la función, el gancho midland_guest_thread_exit (contrato v2 §1). Los de verdad, en rust_c.c;
//   c:    pthread_create (midlanx-core).
// Cada caso corre en un proceso propio (una caída no tapa a las otras) y el principal compara con lo
// esperado. El mismo fuente con -DCONTROL_LLVM, enlazado con LLVM libc pura (sin libmidland-c; ahí pthread_create es el
// de LLVM), es el control: tiene que fallar donde falla LLVM.
//
//    1 gettid                el del kernel
//    2 pthread_self          no nulo, fijo, distinto del principal; en c, el de pthread_create
//    3 pthread_equal         igual a sí mismo, distinto del principal
//    4 rwlock                EDEADLK, EBUSY, ETIMEDOUT, EPERM, y 2×200000 bajo contención
//    5 fin de hilo           un dato por thread y un thread_local de C++ (__cxa_thread_atexit_impl,
//                            lo que llama libc++abi) corren al terminar
//    6 malloc                malloc en el hilo, fin de hilo, TLS y pila liberados, primer malloc del principal
//    7 fin sin gancho        el caso 5 en rust sin el gancho: control, los destructores no corren (F)
//    8 malloc tardío         el primer malloc del hilo está en un thread_local registrado antes del primer
//                            setspecific
//    9 pthread_exit          c: corren los destructores; rust: aborta ruidoso (contrato v2 §4)
//   10 valor de pthread_exit en el join (c). LLVM lo pierde (linux/thread.cpp:514-515)
//   11 setname/getname       del propio hilo y desde el principal sobre su handle (Mesa: u_thread.c:101)
//   12 pthread_spin          EDEADLK, EBUSY, EPERM
//   13 fork                  desde el hilo, con los handlers de pthread_atfork
//   14 join y detach        rust: con el hilo vivo, EINVAL (es de su JoinHandle). c: lo que no se puede (el principal,
//                            uno mismo, uno soltado, atributos malos) da su error y no se cae
//   15 la marca              %fs:0x10 vale "MIDLAND!" en los dos y 0 en el principal; el handle empieza con "MIDLAND!"
//                            en rust y con "MIDTHRD!" en c
//   16 ThreadAtExitCallbackMgr::call() de LLVM suelta su lock (libc/patches/llvm/0005): después de call(),
//      __cxa_thread_atexit_impl vuelve. Sin el parche se traba (SIGALRM a los 2 s)
//   17 thrd_current en dos hilos de Rust vivos a la vez: distintos, e iguales a su pthread_self (en
//      LLVM pura los dos dan {NULL} y resultan "iguales": la falla de la auditoría, Q2)
//   18 __cxa_thread_atexit (el de la isla): un thread_local registrado corre en el fin de hilo, y también uno
//      registrado desde un destructor de TSD, como en glibc
//   19 MAX_RUNS (64): un destructor de TSD que registra un thread_local que vuelve a poner el valor,
//      para siempre: el fin de hilo termina igual (tope por hilo), sin colgarse
//   20 rwlock con preferencia de escritores (PTHREAD_RWLOCK_PREFER_WRITER_NONRECURSIVE_NP): la isla no
//      la implementa; init devuelve 0, avisa por stderr (una vez) y el lock anda con la de lectores
//      (auditoría del paso 2+3 v2). LLVM pura no avisa: el control da F
//   21 el lock recursivo del FILE (libc/patches/llvm/0001-0002) en el hilo: flockfile dos veces, fputs y
//      fprintf adentro, dos funlockfile; y el principal lo toma después. El dueño del lock es la
//      dirección del TLS del hilo, no el tid de LLVM: fuera del principal el `self` de LLVM es nulo y
//      leer su tid daría SIGSEGV. Colgado = SIGALRM (T)
//   22 un thread_local registrado en un atexit: ya no va a correr, avisa por stderr y exit() termina
#define _GNU_SOURCE
#include <elf.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <linux/futex.h>
#include <linux/sched.h>
#include <threads.h>

static long sc(long n, long a, long b, long c, long d, long e) { long r; register long r10 __asm__("r10") = d; register long r8 __asm__("r8") = e;
  __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8) : "rcx", "r11", "memory"); return r; }
static void say(const char *s) { (void)!write(1, s, strlen(s)); }
static _Noreturn void salir(int c) { for (;;) sc(SYS_exit_group, c, 0, 0, 0, 0); }

// El gancho: lo define libc/rt; en el control (LLVM pura) no existe.
extern void midland_guest_thread_exit(void) __attribute__((weak));
// Lo que llama libc++abi para un thread_local de C++ con destructor.
extern int __cxa_thread_atexit_impl(void (*)(void *), void *, void *);
// Lo que llama el compilador (lo reemplaza la isla); en LLVM pura, sin libc++abi, no existe.
extern int __cxa_thread_atexit(void (*)(void *), void *, void *) __attribute__((weak));
// El gestor de C++ de LLVM, por sus nombres (lo mismo que usa la isla).
extern void *llvm_mgr(void) __asm__("_ZN19__llvm_libc_22_1_8_8internal30get_thread_atexit_callback_mgrEv");
extern void llvm_mgr_call(void *) __asm__("_ZN19__llvm_libc_22_1_8_23ThreadAtExitCallbackMgr4callEv");

// ---- el hilo "de Rust", armado a mano ----
static const Elf64_Phdr *pt_tls(void) {
  const Elf64_Phdr *ph = (const Elf64_Phdr *)getauxval(AT_PHDR); unsigned long n = getauxval(AT_PHNUM);
  for (unsigned long i = 0; i < n; i++) if (ph[i].p_type == PT_TLS) return &ph[i];
  return 0;
}
static char *tls_mem; static size_t tls_len;
// La fórmula de lld para local-exec en x86_64 (y la de midland-kernel/thread.rs): la imagen termina
// en tp - ((-vaddr - memsz) & (align - 1)); el Tcb (tp) alineado a max(64, align).
static uintptr_t armar_tls(void) {
  const Elf64_Phdr *t = pt_tls();
  size_t al = t->p_align ? t->p_align : 1, tal = al < 64 ? 64 : al;
  size_t pad = (0 - t->p_vaddr - t->p_memsz) & (al - 1);
  tls_len = t->p_memsz + pad + 2 * tal + 4096;
  tls_mem = mmap(0, tls_len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  uintptr_t tp = ((uintptr_t)tls_mem + t->p_memsz + pad + tal - 1) & ~(uintptr_t)(tal - 1);
  memcpy((void *)(tp - t->p_memsz - pad), (void *)t->p_vaddr, t->p_filesz);
  uintptr_t fs_main; __asm__("mov %%fs:0,%0" : "=r"(fs_main));
  ((uintptr_t *)tp)[0] = tp;                                // %fs:0 = self
  ((uintptr_t *)tp)[2] = 0x4d49444c414e4421ull;             // %fs:0x10 = "MIDLAND!" (contrato v2 §2)
  ((uintptr_t *)tp)[5] = ((uintptr_t *)fs_main)[5];         // %fs:0x28 = el canario del principal
  return tp;
}

enum { PILA = 1 << 20 };
static volatile int ctid;
static int (*cuerpo)(void);
static volatile int resultado = -99;
static int con_gancho;
static int (*cuerpo2)(void);
static int hilo_rust2(void *a) { (void)a; cuerpo2(); if (midland_guest_thread_exit) midland_guest_thread_exit();
  for (;;) sc(SYS_exit, 0, 0, 0, 0, 0); }
static int hilo_rust(void *a) { (void)a;
  resultado = cuerpo();
  if (con_gancho && midland_guest_thread_exit) midland_guest_thread_exit();
  for (;;) sc(SYS_exit, 0, 0, 0, 0, 0); }

static pthread_t visto; static volatile int publicado, seguir;
// Corre `f` en un hilo rust; `mientras` (si no es nulo) corre en el principal con el hilo vivo.
static int en_rust2(int (*f)(void), int gancho, int (*mientras)(void)) {
  cuerpo = f; con_gancho = gancho;
  char *pila = mmap(0, PILA, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
  uintptr_t tp = armar_tls();
  long fl = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD | CLONE_SYSVSEM | CLONE_SETTLS
          | CLONE_PARENT_SETTID | CLONE_CHILD_CLEARTID;
  long r; register long r10 __asm__("r10") = (long)&ctid; register long r8 __asm__("r8") = (long)tp;
  void **sp = (void **)(pila + PILA); *--sp = 0; *--sp = 0; *--sp = (void *)hilo_rust;
  __asm__ volatile("syscall\n test %%rax,%%rax\n jnz 1f\n pop %%rax\n xor %%edi,%%edi\n call *%%rax\n ud2\n 1:"
                   : "=a"(r) : "a"(SYS_clone), "D"(fl), "S"(sp), "d"((long)&ctid), "r"(r10), "r"(r8) : "rcx", "r11", "memory");
  if (r < 0) return 90;
  int m = mientras ? mientras() : 0;
  // El wake del CLEARTID no es privado (kernel/fork.c:1491): FUTEX_WAIT compartido.
  for (int v; (v = __atomic_load_n(&ctid, __ATOMIC_ACQUIRE)) != 0;) sc(SYS_futex, (long)&ctid, FUTEX_WAIT, v, 0, 0);
  munmap(pila, PILA);
  munmap(tls_mem, tls_len);
  return m ? m : resultado;
}
static int en_rust(int (*f)(void), int gancho) { return en_rust2(f, gancho, 0); }

static void *trampolin(void *a) { return (void *)(intptr_t)((int (*)(void))a)(); }
static pthread_t ultimo_c;
static int en_c2(int (*f)(void), int (*mientras)(void)) {
  pthread_t t; void *rv;
  if (pthread_create(&t, 0, trampolin, (void *)f)) return 91;
  ultimo_c = t;
  int m = mientras ? mientras() : 0;
  if (pthread_join(t, &rv)) return 92;
  return m ? m : (int)(intptr_t)rv;
}
static int en_c(int (*f)(void)) { return en_c2(f, 0); }
static int correr(int rust, int (*f)(void)) { return rust ? en_rust(f, 1) : en_c(f); }

// ---- las piezas ----
static pthread_t principal;

static int c_gettid(void) { return gettid() == (pid_t)sc(SYS_gettid, 0, 0, 0, 0, 0) ? 0 : 1; }

static int c_self(void) {
  pthread_t a = pthread_self(), b = pthread_self();
  visto = a;
  if (a.__attrib == 0) return 1;
  if (a.__attrib != b.__attrib) return 2;
  if (a.__attrib == principal.__attrib) return 3;
  thrd_t c = thrd_current();
  if (c.__attrib != a.__attrib) return 5; // thrd_current == pthread_self (Q2)
  return 0;
}
static int c_equal(void) {
  pthread_t a = pthread_self();
  if (!pthread_equal(a, pthread_self())) return 1;
  if (pthread_equal(a, principal)) return 2;
  if (!thrd_equal(thrd_current(), a)) return 3;
  if (thrd_equal(thrd_current(), principal)) return 4;
  return 0;
}

static pthread_rwlock_t rw = PTHREAD_RWLOCK_INITIALIZER;
static volatile int contador;
static int c_rwlock(void) {
  if (pthread_rwlock_wrlock(&rw)) return 1;
  if (pthread_rwlock_wrlock(&rw) != EDEADLK) return 2;
  if (pthread_rwlock_unlock(&rw)) return 4;
  if (pthread_rwlock_rdlock(&rw) || pthread_rwlock_rdlock(&rw)) return 5;
  if (pthread_rwlock_trywrlock(&rw) != EBUSY) return 6;
  struct timespec ya; clock_gettime(CLOCK_REALTIME, &ya);
  if (pthread_rwlock_timedwrlock(&rw, &ya) != ETIMEDOUT) return 7;
  if (pthread_rwlock_unlock(&rw) || pthread_rwlock_unlock(&rw)) return 8;
  if (pthread_rwlock_unlock(&rw) != EPERM) return 9;
  for (int i = 0; i < 200000; i++) { pthread_rwlock_wrlock(&rw); contador++; pthread_rwlock_unlock(&rw); }
  return 0;
}
static void *competir(void *a) {
  (void)a;
  for (int i = 0; i < 200000; i++) { pthread_rwlock_wrlock(&rw); contador++; pthread_rwlock_unlock(&rw); }
  return 0;
}
// 20: init con preferencia de escritores, con stderr a un pipe para leer el aviso.
static int c_rwlock_pref(void) {
  pthread_rwlockattr_t a;
  if (pthread_rwlockattr_init(&a)) return 50;
  if (pthread_rwlockattr_setkind_np(&a, PTHREAD_RWLOCK_PREFER_WRITER_NONRECURSIVE_NP)) return 51;
  int p[2];
  if (pipe(p)) return 52;
  int viejo = dup(2);
  dup2(p[1], 2);
  pthread_rwlock_t l;
  memset(&l, 0x5a, sizeof l); // basura: init la tiene que pisar
  int r = pthread_rwlock_init(&l, &a);
  dup2(viejo, 2);
  close(viejo);
  close(p[1]);
  char buf[256] = {0};
  ssize_t n = read(p[0], buf, sizeof buf - 1);
  close(p[0]);
  if (r) return 53;                                              // antes: ENOTSUP sin inicializar
  if (n <= 0 || !strstr(buf, "preferencia de escritores")) return 54;  // sin aviso
  if (pthread_rwlock_wrlock(&l) || pthread_rwlock_unlock(&l)) return 55;
  if (pthread_rwlock_rdlock(&l) || pthread_rwlock_rdlock(&l)) return 56;
  if (pthread_rwlock_trywrlock(&l) != EBUSY) return 57;
  if (pthread_rwlock_unlock(&l) || pthread_rwlock_unlock(&l)) return 58;
  return pthread_rwlock_destroy(&l) ? 59 : 0;
}

static int c4(int rust) {
  contador = 0;
  pthread_t t;
  if (pthread_create(&t, 0, competir, 0)) return 93;
  int r = correr(rust, c_rwlock);
  pthread_join(t, 0);
  if (r) return r;
  return contador == 400000 ? 0 : 10;
}

static pthread_key_t clave;
static volatile int tsd_corrio, cxx_corrio;
static void dtor_tsd(void *v) { (void)v; tsd_corrio = 1; }
static void dtor_cxx(void *v) { (void)v; cxx_corrio = 1; }
static int c_fin(void) { __cxa_thread_atexit_impl(dtor_cxx, 0, 0); pthread_setspecific(clave, (void *)1); return 0; }
static int c_exit(void) { __cxa_thread_atexit_impl(dtor_cxx, 0, 0); pthread_setspecific(clave, (void *)1); pthread_exit((void *)42); }

static void *(*volatile real_malloc)(size_t) = malloc;
static void (*volatile real_free)(void *) = free;
static int c_malloc(void) { char *p = real_malloc(100); if (!p) return 1; memset(p, 0xa5, 100); real_free(p); return 0; }
static volatile int tardio_corrio;
static void tardio(void *o) { (void)o; tardio_corrio = 1; c_malloc(); }
static int c_tardio(void) { __cxa_thread_atexit_impl(tardio, 0, 0); pthread_setspecific(clave, (void *)1); return 0; }

static pthread_t handle_hilo;
static int c_nombre(void) {
  if (pthread_setname_np(pthread_self(), "midland-h")) return 1;
  char b[16]; if (pthread_getname_np(pthread_self(), b, sizeof b) || strcmp(b, "midland-h")) return 2;
  handle_hilo = pthread_self();
  __atomic_store_n(&publicado, 1, __ATOMIC_RELEASE);
  while (!__atomic_load_n(&seguir, __ATOMIC_ACQUIRE)) sc(SYS_sched_yield, 0, 0, 0, 0, 0);
  if (pthread_getname_np(pthread_self(), b, sizeof b) || strcmp(b, "otro")) return 3;
  return 0;
}
static int nombre_desde_principal(void) {
  while (!__atomic_load_n(&publicado, __ATOMIC_ACQUIRE)) sc(SYS_sched_yield, 0, 0, 0, 0, 0);
  char b[16]; int r = 0;
  if (pthread_getname_np(handle_hilo, b, sizeof b) || strcmp(b, "midland-h")) r = 4;
  else if (pthread_setname_np(handle_hilo, "otro")) r = 5;
  __atomic_store_n(&seguir, 1, __ATOMIC_RELEASE);
  return r;
}

static pthread_spinlock_t sp;
static int c_spin(void) {
  if (pthread_spin_lock(&sp)) return 1;
  if (pthread_spin_lock(&sp) != EDEADLK) return 2;
  if (pthread_spin_trylock(&sp) != EBUSY) return 3;
  if (pthread_spin_unlock(&sp)) return 4;
  if (pthread_spin_unlock(&sp) != EPERM) return 5;
  return 0;
}

static volatile int prep, padre, hijo;
static void a_prep(void) { prep++; }
static void a_padre(void) { padre++; }
static void a_hijo(void) { hijo++; }
static int c_fork(void) {
  pid_t p = fork();
  if (p < 0) return 1;
  if (p == 0) salir(hijo == 1 && gettid() == getpid() ? 0 : 7); // en el hijo: un solo hilo, tid == pid
  int st; if (waitpid(p, &st, 0) != p) return 2;
  if (!WIFEXITED(st) || WEXITSTATUS(st)) return 3;
  return prep == 1 && padre == 1 ? 0 : 4;
}

// Un handle de Midland vale sólo mientras el hilo vive: el join se intenta con el hilo esperando.
static int c_join_isla(void) {
  handle_hilo = pthread_self();
  __atomic_store_n(&publicado, 1, __ATOMIC_RELEASE);
  while (!__atomic_load_n(&seguir, __ATOMIC_ACQUIRE)) sc(SYS_sched_yield, 0, 0, 0, 0, 0);
  return 0;
}
static int join_desde_principal(void) {
  while (!__atomic_load_n(&publicado, __ATOMIC_ACQUIRE)) sc(SYS_sched_yield, 0, 0, 0, 0, 0);
  int r = pthread_join(handle_hilo, 0), d = pthread_detach(handle_hilo);
  __atomic_store_n(&seguir, 1, __ATOMIC_RELEASE);
  return r == EINVAL && d == EINVAL ? 0 : 15;
}

static int c_marca_rust(void) {
  uint64_t m; __asm__("mov %%fs:0x10,%0" : "=r"(m));
  if (m != 0x4d49444c414e4421ull) return 1;
  pthread_t h = pthread_self();
  if (*(const uint64_t *)h.__attrib != 0x4d49444c414e4421ull) return 2;
  return 0;
}
static uint64_t marca_principal = 1;
static int c_marca_c(void) {
  uint64_t m; __asm__("mov %%fs:0x10,%0" : "=r"(m));
  if (m != 0x4d49444c414e4421ull) return 1;
  pthread_t h = pthread_self();
  if (*(const uint64_t *)h.__attrib != 0x4d49445448524421ull) return 2; // "MIDTHRD!"
  return marca_principal == 0 ? 0 : 3;
}

// 14, en c: los errores de join, detach y create.
static volatile int soltado;
static void *t_soltado(void *a) { (void)a; __atomic_store_n(&soltado, 1, __ATOMIC_RELEASE); return 0; }
static void *t_join_principal(void *a) { (void)a;
  return (void *)(intptr_t)(pthread_join(principal, 0) == EINVAL && pthread_detach(principal) == 0 ? 0 : 1); }
static void *t_join_mismo(void *a) { (void)a; return (void *)(intptr_t)(pthread_join(pthread_self(), 0) == EDEADLK ? 0 : 1); }
static void *t_espera(void *a) { (void)a; while (!__atomic_load_n(&seguir, __ATOMIC_ACQUIRE)) sc(SYS_sched_yield, 0, 0, 0, 0, 0); return 0; }
static int t_c11(void *a) { return *(int *)a; }
static int c_errores_de_join(void) {
  pthread_t t; void *rv;
  if (pthread_create(&t, 0, t_join_principal, 0) || pthread_join(t, &rv) || rv) return 60;
  if (pthread_create(&t, 0, t_join_mismo, 0) || pthread_join(t, &rv) || rv) return 61;
  if (pthread_create(&t, 0, t_espera, 0) || pthread_detach(t)) return 62;
  if (pthread_join(t, 0) != EINVAL || pthread_detach(t) != EINVAL) return 63; // soltado, y vivo todavía
  __atomic_store_n(&seguir, 1, __ATOMIC_RELEASE);
  pthread_attr_t a;
  pthread_attr_init(&a);
  if (pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED) || pthread_create(&t, &a, t_soltado, 0)) return 64;
  while (!__atomic_load_n(&soltado, __ATOMIC_ACQUIRE)) sc(SYS_sched_yield, 0, 0, 0, 0, 0);
  a.__stacksize = 1; // setstacksize no deja: a mano
  if (pthread_create(&t, &a, t_soltado, 0) != EINVAL) return 65;
  thrd_t h; int menos = -7, res = 0;
  if (thrd_create(&h, t_c11, &menos) != thrd_success || thrd_join(h, &res) != thrd_success || res != -7) return 66;
  return 0;
}

// 22: exit() ya corrió los thread_local del principal; el que registra un atexit no va a correr.
static int p22[2];
static void atexit_que_registra(void) {
  __cxa_thread_atexit(dtor_cxx, 0, 0);
  char b[256] = {0};
  ssize_t n = read(p22[0], b, sizeof b - 1);
  if (n <= 0 || !strstr(b, "su destructor no va a correr")) salir(70);
}
static int c_aviso_en_exit(void) {
  if (!__cxa_thread_atexit) return 30; // LLVM pura: no hay
  if (pipe(p22)) return 71;
  dup2(p22[1], 2);
  sc(SYS_alarm, 5, 0, 0, 0, 0); // colgado = SIGALRM
  atexit(atexit_que_registra);
  exit(0);
}

// 16: después de call(), un registro nuevo tiene que volver.
static int c_call_mutex(void) {
  llvm_mgr_call(llvm_mgr());
  sc(SYS_alarm, 2, 0, 0, 0, 0); // si se traba, SIGALRM mata el proceso
  __cxa_thread_atexit_impl(dtor_cxx, 0, 0);
  return 0;
}

// 17: dos hilos de Midland vivos a la vez.
static volatile uintptr_t tc[2], ps[2]; static volatile int listos;
static int c_dos(int i) {
  tc[i] = (uintptr_t)thrd_current().__attrib; ps[i] = (uintptr_t)pthread_self().__attrib;
  __atomic_add_fetch(&listos, 1, __ATOMIC_ACQ_REL);
  while (__atomic_load_n(&listos, __ATOMIC_ACQUIRE) < 2) sc(SYS_sched_yield, 0, 0, 0, 0, 0);
  return 0;
}
static int c_dos0(void) { return c_dos(0); }
static int c_dos1(void) { return c_dos(1); }
static int lanzar_otro(void) { // corre en el principal mientras vive el primer hilo de Midland
  char *tm = tls_mem; size_t tl = tls_len; volatile int ct2;
  (void)ct2;
  // el segundo hilo, con su propia pila y su propio TLS
  char *pila = mmap(0, PILA, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
  uintptr_t tp = armar_tls();
  static volatile int ctid2;
  long fl = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD | CLONE_SYSVSEM | CLONE_SETTLS
          | CLONE_PARENT_SETTID | CLONE_CHILD_CLEARTID;
  long r; register long r10 __asm__("r10") = (long)&ctid2; register long r8 __asm__("r8") = (long)tp;
  cuerpo2 = c_dos1;
  void **sp = (void **)(pila + PILA); *--sp = 0; *--sp = 0; *--sp = (void *)hilo_rust2;
  __asm__ volatile("syscall\n test %%rax,%%rax\n jnz 1f\n pop %%rax\n xor %%edi,%%edi\n call *%%rax\n ud2\n 1:"
                   : "=a"(r) : "a"(SYS_clone), "D"(fl), "S"(sp), "d"((long)&ctid2), "r"(r10), "r"(r8) : "rcx", "r11", "memory");
  if (r < 0) return 90;
  for (int v; (v = __atomic_load_n(&ctid2, __ATOMIC_ACQUIRE)) != 0;) sc(SYS_futex, (long)&ctid2, FUTEX_WAIT, v, 0, 0);
  munmap(pila, PILA); munmap(tls_mem, tls_len);
  tls_mem = tm; tls_len = tl; // el primero libera el suyo
  if (tc[0] == 0 || tc[1] == 0 || tc[0] == tc[1]) return 20;
  if (tc[0] != ps[0] || tc[1] != ps[1]) return 21;
  return 0;
}

// 18: __cxa_thread_atexit de la isla, y el registro tardío.
static volatile int tardio_tl_corrio;
static void dtor_tardio_tl(void *v) { (void)v; tardio_tl_corrio = 1; }
static void dtor_que_registra(void *v) { (void)v; if (__cxa_thread_atexit) __cxa_thread_atexit(dtor_tardio_tl, 0, 0); }
static pthread_key_t clave_registra;
static int c_cxa(void) {
  if (!__cxa_thread_atexit) return 30; // LLVM pura: no hay
  __cxa_thread_atexit(dtor_cxx, 0, 0);
  pthread_setspecific(clave_registra, (void *)1);
  return 0;
}

// 19: el ping-pong TSD → thread_local → TSD, cortado por MAX_RUNS.
static pthread_key_t clave_pp; static volatile int pp_tsd, pp_cxx;
static void pp_cxx_dtor(void *v) { (void)v; pp_cxx++; pthread_setspecific(clave_pp, (void *)1); }
static void pp_tsd_dtor(void *v) { (void)v; pp_tsd++; __cxa_thread_atexit_impl(pp_cxx_dtor, 0, 0); }
static int c_pingpong(void) { pthread_setspecific(clave_pp, (void *)1); return 0; }

// ---- un caso en este proceso ----
static FILE *f21;
static int c_stdio(void) {
  flockfile(f21);
  flockfile(f21);
  fputs("hilo: dentro del flockfile\n", f21);
  fprintf(f21, "hilo: %d\n", 21);
  funlockfile(f21);
  funlockfile(f21);
  return 0;
}

static int caso(int c, int rust) {
  principal = pthread_self();
  pthread_key_create(&clave, dtor_tsd);
  int r;
  switch (c) {
  case 1: return correr(rust, c_gettid);
  case 2: r = correr(rust, c_self);
          if (!r && !rust && visto.__attrib != ultimo_c.__attrib) return 4;
          return r;
  case 3: return correr(rust, c_equal);
  case 4: return c4(rust);
  case 20: return correr(rust, c_rwlock_pref);
  case 5: r = correr(rust, c_fin);
          if (r) return r;
          return 12 * !(tsd_corrio && cxx_corrio) + tsd_corrio + 2 * cxx_corrio - 3 * (tsd_corrio && cxx_corrio);
  case 6: r = correr(rust, c_malloc); if (r) return r; return c_malloc();
  case 7: r = en_rust(c_fin, 0); if (r) return r; return tsd_corrio && cxx_corrio ? 0 : 12;
  case 8: r = correr(rust, c_tardio); if (r) return r;
          if (!tardio_corrio) return 16; // el destructor tardío no corrió
          return c_malloc();
  case 9: r = correr(rust, c_exit);
          return (tsd_corrio && cxx_corrio) ? 0 : 12;
  case 10: r = en_c(c_exit); return r == 42 ? 0 : 11;
  case 11: return rust ? en_rust2(c_nombre, 1, nombre_desde_principal) : en_c2(c_nombre, nombre_desde_principal);
  case 12: pthread_spin_init(&sp, 0); return correr(rust, c_spin);
  case 13: pthread_atfork(a_prep, a_padre, a_hijo); return correr(rust, c_fork);
  case 14: return rust ? en_rust2(c_join_isla, 1, join_desde_principal) : c_errores_de_join();
  case 15: __asm__("mov %%fs:0x10,%0" : "=r"(marca_principal));
           return rust ? en_rust(c_marca_rust, 1) : en_c(c_marca_c);
  case 16: return c_call_mutex();
  case 17: return en_rust2(c_dos0, 1, lanzar_otro);
  case 19: pthread_key_create(&clave_pp, pp_tsd_dtor);
           sc(SYS_alarm, 10, 0, 0, 0, 0); // colgado = SIGALRM
           r = en_c(c_pingpong);
           if (r) return r;
           { char l[96]; snprintf(l, sizeof l, "  [ping-pong: %d destructores de TSD, %d thread_local]", pp_tsd, pp_cxx); say(l); }
           return pp_tsd >= 1 && pp_tsd <= 64 ? 0 : 40;
  case 21: f21 = fopen("/dev/null", "w");
           if (!f21) return 50;
           sc(SYS_alarm, 5, 0, 0, 0, 0); // colgado = SIGALRM
           r = correr(rust, c_stdio);
           if (r) return r;
           flockfile(f21); fputs("principal\n", f21); funlockfile(f21); // el hilo lo soltó del todo
           return fclose(f21) == 0 ? 0 : 51;
  case 18: pthread_key_create(&clave_registra, dtor_que_registra);
           r = correr(rust, c_cxa);
           if (r) return r;
           if (!cxx_corrio) return 31;          // el thread_local registrado antes corrió
           return tardio_tl_corrio ? 0 : 33;    // y el registrado por un destructor de TSD, también
  case 22: return c_aviso_en_exit();
  }
  return 99;
}

int main(int argc, char **argv) {
  prctl(PR_SET_DUMPABLE, 0, 0, 0, 0);
  if (argc == 3) salir(caso(atoi(argv[1]), argv[2][0] == 'r'));
  static const char *nombre[] = {"", "gettid", "pthread_self", "pthread_equal", "rwlock", "fin de hilo (TSD + C++)",
                                 "malloc", "fin de hilo sin gancho (control)", "malloc tardío", "pthread_exit",
                                 "valor de pthread_exit (join)", "setname/getname", "pthread_spin", "fork + atfork",
                                 "join/detach: los errores", "la marca del hilo",
                                 "call() suelta su lock (0005)", "thrd_current en 2 hilos de Midland",
                                 "__cxa_thread_atexit y su aviso", "MAX_RUNS (ping-pong TSD/C++)",
                                 "rwlock: preferencia de escritores", "stdio: lock recursivo del FILE", "thread_local en un atexit: aviso"};
  // A anda · S SIGSEGV · B SIGABRT · T SIGALRM (trabado) · F falla (rc != 0, sin señal) · X cualquier falla · - no aplica
#ifdef CONTROL_LLVM
  // rust: falla todo lo que lee el self de LLVM. c: el valor de pthread_exit (10), los errores de join (14), la marca
  // (15), el __cxa_thread_atexit de la isla (18, 22) y el aviso del rwlock (20).
  static const char *esperado[2] = {"-SFSSFAFFSXSSSSS-FF-FAF",
                                    "-AAAAAA-AAFAAAXFA-FAFAF"};
#else
  static const char *esperado[2] = {"-AAAAAAFAB-AAAAA-AA-AA-",
                                    "-AAAAAA-AAAAAAAAA-AAAAA"};
#endif
  int malos = 0;
  for (int k = 0; k < 2; k++)
    for (int c = 1; c <= 22; c++) {
      char e = esperado[k][c];
      if (e == '-') continue;
      pid_t p = fork();
      if (p == 0) { char n[4]; snprintf(n, sizeof n, "%d", c); char *av[] = {argv[0], n, k ? "c" : "rust", 0}; execv("/proc/self/exe", av); _exit(98); }
      int st; waitpid(p, &st, 0);
      char o = WIFSIGNALED(st) ? (WTERMSIG(st) == 11 ? 'S' : WTERMSIG(st) == 6 ? 'B' : WTERMSIG(st) == 14 ? 'T' : '?') : (WEXITSTATUS(st) ? 'F' : 'A');
      int ok = e == 'X' ? o != 'A' : o == e;
      char linea[200];
      snprintf(linea, sizeof linea, "%-5s %2d %-30s %s obtenido %c (esperado %c)", k ? "c" : "rust", c, nombre[c], ok ? "ok   " : "FALLA", o, e);
      say(linea);
      if (!ok || o == 'F' || o == '?') { snprintf(linea, sizeof linea, "  [rc %d, señal %d]", WIFEXITED(st) ? WEXITSTATUS(st) : -1, WIFSIGNALED(st) ? WTERMSIG(st) : 0); say(linea); }
      say("\n");
      malos += !ok;
    }
  say(malos ? "hilos: hay fallas\n" : "hilos: OK\n");
  return malos ? 1 : 0;
}
