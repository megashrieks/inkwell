#pragma once
// Benchmark harness: one small executable per benchmark (bench/bench_*.cpp), each isolating one
// workload so that a profiler run on the executable shows only that workload. Cases measure one
// iteration of their workload through Bench::run, after their own setup:
//
//   BENCH(cascade_hover_cards_10k) {
//     Tree* t = make_cards(10000);            // setup: not measured
//     bool on = false;
//     b.run([&] {                             // one iteration
//       set_hover(t, on = !on);
//       ResolveStats st = t->resolve();
//       b.count("resolved", st.resolved);     // per iteration work counters
//     });
//   }
//
// run() warms up, picks a batch size so one timed sample lasts at least 200 us, then takes samples
// until the median is stable (its standard error below 0.5%, at least 10 samples) or the time
// budget is spent. Reported: median, min, p10, p90 and mean per iteration, the noise (scaled
// median absolute deviation over the median), calling-thread heap allocations per iteration
// (worker threads are not counted), the counters averaged per iteration, and fixed metrics.
//
// Flags (every bench executable):
//   --filter a,b        the cases whose name contains one of the words
//   --repeat N          exactly N timed samples per case
//   --under-load        label timings provisional in text and JSON reports
//   --seconds S         time budget per case (default 1)
//   --smoke             three iterations per case, nothing measured (CI keeps every executable working)
//   --json out.jsonl    appends one JSON line per case: name, commit, machine, power source, metrics
//   --profile out.json  Chrome trace of a short profiled pass after the measurement (IW_ZONE zones)
//   --sample out        sampled profile of a pass after the measurement: out.folded (collapsed
//                       stacks), out.html (flame graph), out.lines.txt (hot source lines)
//   --hz N              sampling rate for --sample (default 2000)
//   --mem-report out    appends where the process memory goes after each case's measurement (the
//                       case's data still alive): perf/memory.h's walk, our heap and arenas
//   --no-pin            leaves the thread where the OS puts it (by default it runs on the fastest
//                       cores at high priority, without power throttling: steadier numbers)
//   --list              prints the case names
// --profile and --sample take the case name as a suffix when the executable runs several cases
// (out.cascade_hover_cards_10k.json). The profiled and sampled passes run after the timed samples,
// so they never disturb the numbers. Profiles cover whole iterations, including setup and observation;
// their nanoseconds per iteration and sampling overhead use that same whole-iteration duration.
#include "base/base.h"

#include <stdio.h>

namespace iw::bench {

struct Bench;
using CaseFn = void (*)(Bench& b);

struct Case {
  const char* name;
  CaseFn fn;
  Case* next;
};

struct Register {
  explicit Register(Case* c);
};

struct Stats {
  f64 median = 0, min = 0, p10 = 0, p90 = 0, mean = 0, noise = 0;  // ns per iteration; noise: fraction
  u32 samples = 0;
  u64 iterations = 0;
  f64 allocs = 0;  // heap allocations per iteration
};

struct Bench {
  const char* name = "";
  // Per iteration work counters (count) and fixed values (metric), in the order first given.
  Array<const char*> counter_keys;
  Array<f64> counter_sums;
  Array<const char*> metric_keys;
  Array<f64> metric_values;
  Array<const char*> metric_units;
  Stats stats;
  // Check the workload's observable effect, not time or allocations (which may legitimately be zero).
  // A failed check rejects this case before its results can be written, including in --smoke.
  const char* work_error = nullptr;
  void require_work(bool did_work, const char* why) {
    if (!did_work) work_error = why;
  }
  Stats sampled;        // the sampled stretches of the sampling pass (--sample)
  f64 sampling_base = 0;  // the median of its paused stretches: sampled.median / it - 1 is the overhead
  f64 seconds = 1;
  u32 repeat = 0;
  bool smoke = false;
  bool counting = false;
  bool ran = false;
  u64 counted_iterations = 0;
  String profile_path, sample_path;
  u32 hz = 2000;
  // Memory after the measurement, the case's data still alive (bytes): the heap (heap_use: ours on
  // Windows, the process's C heap elsewhere), our arenas, the process's private resident memory and
  // commit (perf::memory_totals).
  u64 mem_heap = 0, mem_arenas = 0, mem_private = 0, mem_commit = 0;
  String mem_report_path;

  // Measures fn (one iteration of the workload). Call once per case.
  template<typename F> void run(F&& fn);
  // Times fn like run() without counters, profiles or samples: a second workload of the case to
  // compare with (the direct path of the overhead suite), reported through metric().
  template<typename F> Stats measure(F&& fn);
  // The abstraction tax (bench/tax.h): an abstraction (abs) against the same work written by hand
  // against the layer below (hand), timed in alternating samples (abs, hand, abs, hand...) so both
  // see the same machine load; call once per case instead of run(). same() compares the two sides'
  // outputs (true when identical); pair() calls it once before timing (smoke runs too) and fails the
  // case when it returns false, so no case can report a ratio without a verdict:
  //   b.pair([&] { keep(sum(*opaque(&a))); }, [&] { keep(raw_sum(opaque(a.data), a.len)); },
  //          [&] { return sum(a) == raw_sum(a.data, a.len); });
  // abs is the case's measurement (stats, counters, profiles and samples are its); hand is reported
  // as metrics:
  //   tax_x                the median of the per-sample ratios abs / hand (neighbouring samples)
  //   tax_p10, tax_p90     their spread
  //   hand_ns, hand_p10, hand_p90, hand_noise, hand_allocs   the hand side's own numbers
  //   extra_allocs         heap allocations per iteration the abstraction adds
  //   identical            same()'s verdict
  // Either side may be steps(reset, fn) instead of fn: reset() runs before every iteration outside
  // the timing (restores the state fn starts from: frees the previous instance, runs the frame that
  // clears the invalidation fn sets), and each iteration of fn is timed alone with the cycle counter
  // (its own overhead subtracted; for iterations of 100 ns and more):
  //   b.pair(steps([&] { s->frame(); }, [&] { s->send(move); }), [&] { hand_move(); }, same);
  template<typename A, typename H, typename S> void pair(A&& abs, H&& hand, S&& same);
  Stats hand;  // after pair()
  // Events (or other units of work) one iteration of each side handles, set before pair(): times
  // are then per unit, so the ratio compares one event with one event. A sequence of events per
  // iteration keeps what an iteration costs around its events (the loop, reloading the captured
  // state) out of nanosecond events:
  //   b.abs_ops = b.hand_ops = 16;
  //   b.pair([&] { for (u32 i = 0; i < 16; i++) click(); }, [&] { for (u32 i = 0; i < 16; i++) hand_click(); }, same);
  u32 abs_ops = 1, hand_ops = 1;
  // Adds v to a per-iteration counter (call inside the iteration): reported averaged per iteration.
  void count(const char* key, f64 v);
  // A value that does not depend on the iteration count (bytes per element, quads per frame...).
  void metric(const char* key, f64 v, const char* unit = "");
  // The case cannot run here (no such GPU on this machine...): reported as skipped, instead of run().
  void skip(const char* why);
  const char* skipped = nullptr;
  // The case's output is wrong (a tax case whose two sides differ): it still runs and reports, then
  // the executable exits with 1, so smoke runs catch it.
  //   if (!same_draw_list(a, h)) b.fail("the draw lists differ");
  void fail(const char* why) { failed = why; }
  const char* failed = nullptr;

  // Internal (harness.cpp). An Iter runs n iterations of its workload in a loop of its own: no
  // indirect call per iteration inside the timed samples (it would weigh on nanosecond workloads).
  // It returns the nanoseconds it timed itself (steps(): negative for a plain workload, which the
  // harness times as a whole) and the heap allocations of its untimed steps (not counted).
  struct IterTime {
    f64 ns;
    u64 untimed_allocs;
  };
  using Iter = IterTime (*)(void* ctx, u64 n);
  void run_impl(Iter iter, void* ctx);
  void pair_impl(bool same, Iter abs, void* abs_ctx, Iter hand, void* hand_ctx);
  void after_run(Iter iter, void* ctx, u64 batch);  // memory, profiled and sampled passes
  Stats time_loop(Iter iter, void* ctx, u64* batch_out);
};

template<typename Clock>
f64 profile_iteration_ns(Bench::Iter iter, void* ctx, u64 n, Clock now) {
  u64 start = now();
  iter(ctx, n);
  return (f64)(now() - start) / (f64)n;
}

// Numbers the workloads compute, kept alive so the compiler cannot drop the work.
extern volatile u64 g_sink;
IW_INLINE void keep(u64 v) { g_sink = g_sink + v; }
// Returns p unchanged, but the compiler can no longer prove where it points, so a call that reads
// through it is not hoisted out of the timing loop as a pure call (free: no instruction emitted).
//   b.pair([&] { keep(sum(*opaque(&a))); }, [&] { keep(raw_sum(opaque(a.data), a.len)); }, same);
template<typename T> IW_INLINE T* opaque(T* p) {
  __asm__ volatile("" : "+r"(p));
  return p;
}

// run/measure/pair: reset and optional observe run outside each iteration's timer.
// b.run(steps(reset, frame, [&] { b.require_work(did_move(), "row did not move"); }));
struct NoObservation {};
template<typename R, typename F, typename O = NoObservation> struct Steps {
  R reset;
  F fn;
  O observe;
};
template<typename R, typename F> Steps<typename RemoveRef<R>::Type, typename RemoveRef<F>::Type> steps(R&& reset, F&& fn) {
  return {static_cast<R&&>(reset), static_cast<F&&>(fn), {}};
}
template<typename R, typename F, typename O> auto steps(R&& reset, F&& fn, O&& observe) {
  return Steps<typename RemoveRef<R>::Type, typename RemoveRef<F>::Type, typename RemoveRef<O>::Type>{
      static_cast<R&&>(reset), static_cast<F&&>(fn), static_cast<O&&>(observe)};
}

// The cycle counter that times single iterations of steps(): read with the instructions around it
// finished (fenced), converted with g_ticks.ns (calibrated against time_ns at the first use);
// g_ticks.overhead is what an empty begin/end pair reads.
#if defined(__x86_64__) || defined(_M_X64)
IW_INLINE u64 tick_begin() {
  __builtin_ia32_lfence();
  u64 t = __builtin_ia32_rdtsc();
  __builtin_ia32_lfence();
  return t;
}
IW_INLINE u64 tick_end() {
  unsigned aux;
  u64 t = __builtin_ia32_rdtscp(&aux);
  __builtin_ia32_lfence();
  return t;
}
#elif defined(__aarch64__)
IW_INLINE u64 tick_begin() {
  u64 t;
  __asm__ volatile("isb\n\tmrs %0, cntvct_el0" : "=r"(t)::"memory");
  return t;
}
IW_INLINE u64 tick_end() { return tick_begin(); }
#else
IW_INLINE u64 tick_begin() { return time_ns(); }
IW_INLINE u64 tick_end() { return time_ns(); }
#endif
struct TickScale {
  f64 ns = 0;        // per tick (0: not calibrated yet)
  f64 overhead = 0;  // ticks
};
extern TickScale g_ticks;
void calibrate_ticks();

// n iterations of the workload F. The empty asm with a memory clobber ends each iteration as an
// opaque call would (results stored, inputs reloaded: nothing hoisted or merged across iterations)
// without emitting an instruction.
template<typename F> struct IterOf {
  static Bench::IterTime call(void* ctx, u64 n) {
    F& f = *(F*)ctx;
    for (u64 i = 0; i < n; i++) {
      f();
      __asm__ volatile("" ::: "memory");
    }
    return {-1, 0};
  }
};
template<typename R, typename F, typename O> struct IterOf<Steps<R, F, O>> {
  template<typename Begin, typename End>
  static Bench::IterTime sample(Steps<R, F, O>& s, u64 n, TickScale scale, Begin begin, End end) {
    u64 ticks = 0, allocs = 0;
    for (u64 i = 0; i < n; i++) {
      u64 a0 = heap_alloc_count();
      s.reset();
      allocs += heap_alloc_count() - a0;
      __asm__ volatile("" ::: "memory");
      u64 a = begin();
      s.fn();
      __asm__ volatile("" ::: "memory");
      ticks += end() - a;
      if constexpr (!__is_same(O, NoObservation)) {
        u64 a1 = heap_alloc_count();
        s.observe();
        allocs += heap_alloc_count() - a1;
      }
    }
    return {max(0.0, ((f64)ticks - (f64)n * scale.overhead) * scale.ns), allocs};
  }
  static Bench::IterTime call(void* ctx, u64 n) {
    if (!g_ticks.ns) calibrate_ticks();
    return sample(*(Steps<R, F, O>*)ctx, n, g_ticks, [] { return tick_begin(); }, [] { return tick_end(); });
  }
};

template<typename F> void Bench::run(F&& fn) {
  run_impl(&IterOf<typename RemoveRef<F>::Type>::call, (void*)&fn);
}

template<typename A, typename H, typename S> void Bench::pair(A&& abs, H&& hand, S&& same) {
  static_assert(__is_same(decltype(same()), bool), "Bench::pair: same() returns true when both sides produced the same output");
  pair_impl(same(), &IterOf<typename RemoveRef<A>::Type>::call, (void*)&abs, &IterOf<typename RemoveRef<H>::Type>::call,
            (void*)&hand);
}

template<typename F> Stats Bench::measure(F&& fn) {
  Iter iter = &IterOf<typename RemoveRef<F>::Type>::call;
  if (smoke) {
    iter((void*)&fn, 3);
    return {};
  }
  u64 batch;
  bool was = counting;
  counting = false;
  Stats s = time_loop(iter, (void*)&fn, &batch);
  counting = was;
  return s;
}

// Process memory: private (committed) bytes, for memory-per-element estimates.
u64 private_bytes();

}  // namespace iw::bench

#define BENCH(name) \
  static void iw_bench_##name(::iw::bench::Bench& b); \
  static ::iw::bench::Case iw_bench_case_##name = {#name, iw_bench_##name, nullptr}; \
  static const ::iw::bench::Register iw_bench_register_##name(&iw_bench_case_##name); \
  static void iw_bench_##name([[maybe_unused]] ::iw::bench::Bench& b)
