#pragma once
// Helpers shared by the model and json tests: benchmark output (printed with -v only) and timing.
#include "test.h"

#include <stdio.h>
#include <stdlib.h>
#if IW_OS_MACOS
#include <crt_externs.h>
#endif

namespace iw::test {

// True when the test binary runs with -v. Read from the process arguments, so the runner needs
// no change.
inline bool bench_verbose() {
  static i32 cached = -1;
  if (cached >= 0) return cached != 0;
  cached = 0;
#if IW_OS_WINDOWS
  for (i32 i = 1; i < __argc; i++)
    if (__argv && __argv[i] && strcmp(__argv[i], "-v") == 0) cached = 1;
#elif IW_OS_MACOS
  i32 argc = *_NSGetArgc();
  char** argv = *_NSGetArgv();
  for (i32 i = 1; i < argc; i++)
    if (strcmp(argv[i], "-v") == 0) cached = 1;
#else
  FILE* f = fopen("/proc/self/cmdline", "rb");
  if (f) {
    char buf[4096];
    usize n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    for (usize i = 0; i < n;) {
      usize len = strlen(buf + i);
      if (i > 0 && len == 2 && buf[i] == '-' && buf[i + 1] == 'v') cached = 1;
      i += len + 1;
    }
  }
#endif
  return cached != 0;
}

// Benchmark line, printed only with -v.
inline void bench(const char* fmt, ...) IW_PRINTF(1, 2);
inline void bench(const char* fmt, ...) {
  if (!bench_verbose()) return;
  va_list args;
  va_start(args, fmt);
  printf("  bench: ");
  vprintf(fmt, args);
  printf("\n");
  va_end(args);
  fflush(stdout);
}

// Best (minimum) time of runs calls of f, in nanoseconds per call.
template<typename F> f64 best_ns(u32 runs, F&& f) {
  f64 best = 1e300;
  for (u32 i = 0; i < runs; i++) {
    u64 t0 = time_ns();
    f();
    f64 t = (f64)(time_ns() - t0);
    if (t < best) best = t;
  }
  return best;
}

}  // namespace iw::test
