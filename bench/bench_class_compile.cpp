// The utility class compiler on generated class samples:
// compiling strings it has not seen (cold: each round prefixes spaces, a new cache key for
// the same work) and looking up compiled ones (cached: what every element's resolution costs).
#include "harness.h"
#include "ui/classes.h"
#include "../tests/data/class_samples.h"

using namespace iw;
using namespace iw::bench;
using namespace iw::ui;

namespace {
using test_data::class_samples;
constexpr u32 kUiCount = IW_COUNT(class_samples);
}  // namespace

BENCH(class_compile_cold) {
  classes_set_log_unknown(false);
  classes_compile("p-4 hover:bg-accent");  // one-time table setup
  usize bytes = 0;
  for (const char* classes : class_samples) bytes += strlen(classes);
  // Each iteration compiles every string with a new number of leading spaces: new keys, same work.
  Arena mem;
  u32 round = 0;
  b.metric("strings", kUiCount);
  b.metric("avg_bytes", (f64)bytes / kUiCount, "bytes");
  b.run([&] {
    round++;
    ArenaScope scope(mem);
    for (const char* classes : class_samples) {
      usize n = strlen(classes);
      char* s = (char*)arena_alloc(mem, n + round % 64 + 1, 1);
      memset(s, ' ', round % 64 + 1);
      memcpy(s + round % 64 + 1, classes, n);
      keep((u64)(uintptr_t)classes_compile(Str(s, n + round % 64 + 1)));
    }
    if (round % 64 == 63) classes_sweep();  // the sets nothing references go (the cache stays small)
    b.count("strings", kUiCount);
  });
}

BENCH(class_compile_cached) {
  classes_set_log_unknown(false);
  for (const char* classes : class_samples) classes_retain(classes_compile(cstr(classes)));
  b.run([&] {
    for (const char* classes : class_samples) keep((u64)(uintptr_t)classes_compile(cstr(classes)));
    b.count("lookups", kUiCount);
  });
}

// Implementation files last (unity build).
#include "ui/theme.cpp"
#include "ui/classes.cpp"
#include "unity_base.inc"
