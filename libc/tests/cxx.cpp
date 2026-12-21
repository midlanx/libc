// Prueba de humo de C++ estático sin glibc: libc++, libc++abi y libunwind sobre LLVM libc y las
// piezas C23 de Midland (pthread_mutex/cond, dl_iterate_phdr).
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <format>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#define CHECK(cond, msg)                                                         \
  do {                                                                           \
    if (!(cond)) {                                                               \
      std::printf("FALLA %s:%d: %s\n", __FILE__, __LINE__, msg);                 \
      return 1;                                                                  \
    }                                                                            \
  } while (0)

static int test_threads_mutex() {
  std::mutex m;
  long counter = 0;
  constexpr int kThreads = 8, kIters = 10000;
  std::vector<std::thread> ts;
  for (int i = 0; i < kThreads; i++)
    ts.emplace_back([&] {
      for (int j = 0; j < kIters; j++) {
        std::lock_guard<std::mutex> g(m);
        counter++;
      }
    });
  for (auto &t : ts) t.join();
  CHECK(counter == (long)kThreads * kIters, "total del contador incorrecto");
  std::puts("ok std::thread + std::mutex");
  return 0;
}

static int test_recursive() {
  std::recursive_mutex rm;
  rm.lock();
  rm.lock();
  rm.lock();
  rm.unlock();
  rm.unlock();
  rm.unlock();
  // otro hilo debe poder tomarlo una vez liberado del todo
  bool got = false;
  std::thread t([&] { got = rm.try_lock(); if (got) rm.unlock(); });
  t.join();
  CHECK(got, "recursive_mutex no quedó libre tras 3 unlock");
  std::puts("ok std::recursive_mutex");
  return 0;
}

static int test_condvar() {
  std::mutex m;
  std::condition_variable cv;
  std::vector<int> q;
  bool done = false;
  long sum = 0;
  std::thread consumer([&] {
    std::unique_lock<std::mutex> lk(m);
    for (;;) {
      cv.wait(lk, [&] { return !q.empty() || done; });
      while (!q.empty()) { sum += q.back(); q.pop_back(); }
      if (done) break;
    }
  });
  for (int i = 1; i <= 100; i++) {
    { std::lock_guard<std::mutex> g(m); q.push_back(i); }
    cv.notify_one();
  }
  { std::lock_guard<std::mutex> g(m); done = true; }
  cv.notify_all();
  consumer.join();
  CHECK(sum == 5050, "productor/consumidor: suma incorrecta");

  using namespace std::chrono;
  std::unique_lock<std::mutex> lk(m);
  auto t0 = steady_clock::now();
  auto st = cv.wait_for(lk, milliseconds(30));
  auto el = duration_cast<milliseconds>(steady_clock::now() - t0);
  CHECK(st == std::cv_status::timeout, "wait_for no devolvió timeout");
  CHECK(el.count() >= 30, "wait_for volvió antes del timeout");
  std::puts("ok std::condition_variable");
  return 0;
}

static int test_thread_id() {
  auto main_id = std::this_thread::get_id();
  CHECK(main_id == std::this_thread::get_id(), "get_id no es igual a sí mismo");
  std::thread::id other;
  std::thread t([&] { other = std::this_thread::get_id(); });
  t.join();
  CHECK(other != main_id, "get_id igual entre hilos distintos");
  std::puts("ok std::this_thread::get_id");
  return 0;
}

static int g_dtors = 0;
struct Guard { ~Guard() { g_dtors++; } };

[[gnu::noinline]] static void thrower(int depth) {
  Guard g;
  if (depth == 0) throw std::runtime_error("boom");
  thrower(depth - 1);
}

static int test_exceptions() {
  bool caught = false;
  std::string what;
  try {
    thrower(3);
  } catch (const std::runtime_error &e) {
    caught = true;
    what = e.what();
  }
  CHECK(caught, "no se capturó runtime_error");
  CHECK(what == "boom", "mensaje de la excepción incorrecto");
  CHECK(g_dtors == 4, "no corrieron los destructores durante el unwinding");
  std::puts("ok excepciones + unwinding");
  return 0;
}

static int test_containers() {
  std::unordered_map<std::string, int> m;
  for (int i = 0; i < 1000; i++) m[std::to_string(i)] = i;
  CHECK(m.size() == 1000 && m.at("777") == 777, "unordered_map");
  std::vector<int> v;
  for (int i = 0; i < 1000; i++) v.push_back(i);
  CHECK(v.size() == 1000 && v[999] == 999, "vector");
  std::string s = "hola";
  s += " mundo";
  CHECK(s == "hola mundo", "string");
  std::string f = std::format("{}-{:04}-{}", "x", 42, s);
  CHECK(f == "x-0042-hola mundo", "std::format");
  std::puts("ok contenedores, string, format");
  return 0;
}

int main() {
  if (test_threads_mutex()) return 1;
  if (test_recursive()) return 1;
  if (test_condvar()) return 1;
  if (test_thread_id()) return 1;
  if (test_exceptions()) return 1;
  if (test_containers()) return 1;
  std::puts("cxx: todo ok");
  return 0;
}
