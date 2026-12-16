// Benchmark harness (bench/harness.h): measurement, statistics, reports, profiled and sampled passes.
// Included by every bench executable with the implementation files (unity build).
#include "harness.h"
#include "perf/flame.h"
#include "perf/memory.h"
#include "perf/sampler.h"
#include "perf/sort.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#if IW_OS_WINDOWS
#include <windows.h>
#include <intrin.h>
#elif IW_OS_LINUX
#include <cpuid.h>
#include <unistd.h>
#elif IW_OS_MACOS
#include <mach/mach.h>
#include <sys/sysctl.h>
#include <unistd.h>
#endif

// The build passes the commit it built (build.bat / build.sh bench): a bare hex token, stringified.
#define IW_BENCH_STR2(x) #x
#define IW_BENCH_STR(x) IW_BENCH_STR2(x)
#ifdef IW_COMMIT
#define IW_BENCH_COMMIT IW_BENCH_STR(IW_COMMIT)
#else
#define IW_BENCH_COMMIT "unknown"
#endif
#ifndef IW_DIRTY
#define IW_DIRTY 0
#endif

namespace iw::bench {

volatile u64 g_sink = 0;

namespace harness_impl {

Case* g_first = nullptr;
Case* g_last = nullptr;

struct Options {
  Array<Str> filters;
  u32 repeat = 0;
  f64 seconds = 1;
  bool smoke = false;
  bool under_load = false;
  bool list = false;
  const char* json = nullptr;
  const char* profile = nullptr;
  const char* sample = nullptr;
  const char* mem_report = nullptr;
  u32 hz = 2000;
  bool pin = true;
  u32 selected = 0;  // cases that will run
  char exe[128] = "bench";
};
Options g_opt;

bool selected(const Case& c) {
  if (!g_opt.filters.len) return true;
  for (Str f : g_opt.filters)
    if (find(cstr(c.name), f) >= 0) return true;
  return false;
}

// out.ext, or out.<case>.ext when several cases run (so they do not overwrite each other).
String output_path(const char* base, const char* case_name, const char* ext) {
  String s;
  Str b = cstr(base);
  if (ends_with(b, cstr(ext))) b = {b.ptr, b.len() - strlen(ext)};
  s.append(b);
  if (g_opt.selected > 1) {
    s.append('.');
    s.append(cstr(case_name));
  }
  s.append(cstr(ext));
  return s;
}

f64 median_sorted(const f64* v, u32 n) { return n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) * 0.5; }

Stats summarize(const Array<f64>& samples) {
  Stats s;
  u32 n = samples.len;
  if (!n) return s;
  ArenaScope scope(scratch());
  f64* v = arena_array<f64>(scratch(), n);
  memcpy(v, samples.data, n * sizeof(f64));
  perf::sort(v, n, [](f64 a, f64 b) { return a < b; });
  s.samples = n;
  s.median = median_sorted(v, n);
  s.min = v[0];
  s.p10 = v[(u32)floor(0.1 * (n - 1))];
  s.p90 = v[(u32)ceil(0.9 * (n - 1))];
  f64 sum = 0;
  for (u32 i = 0; i < n; i++) sum += v[i];
  s.mean = sum / n;
  for (u32 i = 0; i < n; i++) v[i] = fabs(v[i] - s.median);
  perf::sort(v, n, [](f64 a, f64 b) { return a < b; });
  f64 mad = median_sorted(v, n) * 1.4826;  // a standard deviation estimate robust to outliers
  s.noise = s.median > 0 ? mad / s.median : 0;
  return s;
}

void print_time(char* buf, usize cap, f64 ns) {
  if (ns < 1e3) snprintf(buf, cap, "%.1f ns", ns);
  else if (ns < 1e6) snprintf(buf, cap, "%.2f us", ns * 1e-3);
  else snprintf(buf, cap, "%.3f ms", ns * 1e-6);
}

void json_str(String& o, Str s) {
  o.append('"');
  for (char c : s) {
    if (c == '"' || c == '\\') o.append('\\');
    if ((u8)c >= 0x20) o.append(c);
  }
  o.append('"');
}

// ---- Machine

String cpu_name() {
  String s;
#if IW_OS_MACOS
  char buf[256];
  size_t n = sizeof buf;
  if (sysctlbyname("machdep.cpu.brand_string", buf, &n, nullptr, 0) == 0) s.append(cstr(buf));
#elif defined(__x86_64__) || defined(_M_X64)
  unsigned regs[12];
  for (u32 i = 0; i < 3; i++) {
#if IW_OS_WINDOWS
    int r[4];
    __cpuid(r, (int)(0x80000002u + i));
    memcpy(regs + i * 4, r, 16);
#else
    __get_cpuid(0x80000002u + i, &regs[i * 4], &regs[i * 4 + 1], &regs[i * 4 + 2], &regs[i * 4 + 3]);
#endif
  }
  char b[49];
  memcpy(b, regs, 48);
  b[48] = 0;
  Str t = cstr(b);
  while (t.len() && t.ptr[0] == ' ') t = sub(t, 1);
  s.append(t);
#endif
  if (!s.len()) s.append("unknown");
  return s;
}

String host_name() {
  String s;
  char buf[256] = {};
#if IW_OS_WINDOWS
  DWORD n = sizeof buf;
  if (GetComputerNameA(buf, &n)) s.append(Str(buf, n));
#else
  if (gethostname(buf, sizeof buf - 1) == 0) s.append(cstr(buf));
#endif
  if (!s.len()) s.append("unknown");
  return s;
}

const char* power_source() {
#if IW_OS_WINDOWS
  SYSTEM_POWER_STATUS p;
  if (GetSystemPowerStatus(&p)) {
    if (p.ACLineStatus == 1) return "ac";
    if (p.ACLineStatus == 0) return "battery";
  }
  return "unknown";
#elif IW_OS_LINUX
  // A machine without a battery runs on AC (desktops, CI); otherwise the adapter's online flag.
  static const char* const kAdapters[] = {"/sys/class/power_supply/AC/online", "/sys/class/power_supply/AC0/online",
                                          "/sys/class/power_supply/ADP1/online", "/sys/class/power_supply/ACAD/online"};
  for (const char* a : kAdapters) {
    Array<u8> d;
    if (perf::sampler_impl::read_stream(a, &d) && d.len) return d[0] == '1' ? "ac" : "battery";
  }
  Array<u8> b;
  return perf::sampler_impl::read_stream("/sys/class/power_supply/BAT0/status", &b) ? "unknown" : "ac";
#else
  return "unknown";
#endif
}

const char* os_name() {
#if IW_OS_WINDOWS
  return "windows";
#elif IW_OS_LINUX
  return "linux";
#else
  return "macos";
#endif
}

struct Machine {
  String host, cpu;
  const char* power = "unknown";
  bool ready = false;
};
Machine g_machine;
const Machine& machine() {
  if (!g_machine.ready) {
    g_machine.host = host_name();
    g_machine.cpu = cpu_name();
    g_machine.power = power_source();
    g_machine.ready = true;
  }
  return g_machine;
}

// Keeps the measuring thread on the fastest cores (the performance cores of a hybrid CPU) at high
// priority and without power throttling, so timings do not mix core types, frequencies and
// migrations. Returns how many logical processors it may run on (0: unchanged).
u32 pin_thread() {
#if IW_OS_WINDOWS
  ULONG len = 0;
  GetSystemCpuSetInformation(nullptr, 0, &len, GetCurrentProcess(), 0);
  if (!len) return 0;
  ArenaScope scope(scratch());
  u8* buf = arena_array<u8>(scratch(), len);
  if (!GetSystemCpuSetInformation((PSYSTEM_CPU_SET_INFORMATION)buf, len, &len, GetCurrentProcess(), 0)) return 0;
  BYTE best = 0;
  for (ULONG at = 0; at < len;) {
    const SYSTEM_CPU_SET_INFORMATION* s = (const SYSTEM_CPU_SET_INFORMATION*)(buf + at);
    if (s->Type == CpuSetInformation) best = max(best, s->CpuSet.EfficiencyClass);
    at += s->Size;
  }
  ULONG ids[256];
  u32 n = 0;
  for (ULONG at = 0; at < len && n < IW_COUNT(ids);) {
    const SYSTEM_CPU_SET_INFORMATION* s = (const SYSTEM_CPU_SET_INFORMATION*)(buf + at);
    if (s->Type == CpuSetInformation && s->CpuSet.EfficiencyClass == best) ids[n++] = s->CpuSet.Id;
    at += s->Size;
  }
  if (n) SetThreadSelectedCpuSets(GetCurrentThread(), ids, n);
  THREAD_POWER_THROTTLING_STATE ps = {};
  ps.Version = THREAD_POWER_THROTTLING_CURRENT_VERSION;
  ps.ControlMask = THREAD_POWER_THROTTLING_EXECUTION_SPEED;
  ps.StateMask = 0;  // never throttled
  SetThreadInformation(GetCurrentThread(), ThreadPowerThrottling, &ps, sizeof ps);
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
  return n;
#else
  return 0;
#endif
}

// ---- Reports

void report_text(const Bench& b) {
  char med[32], mn[32], p90[32];
  print_time(med, sizeof med, b.stats.median);
  print_time(mn, sizeof mn, b.stats.min);
  print_time(p90, sizeof p90, b.stats.p90);
  printf("%-40s %12s  (min %s, p90 %s, noise %.1f%%, %u samples, %llu iterations, %.2f calling-thread allocs/iter)\n", b.name, med, mn, p90,
         b.stats.noise * 100, b.stats.samples, (unsigned long long)b.stats.iterations, b.stats.allocs);
  if (b.counter_keys.len) {
    printf("    ");
    for (u32 i = 0; i < b.counter_keys.len; i++)
      printf("%s %.6g%s", b.counter_keys[i], b.counted_iterations ? b.counter_sums[i] / (f64)b.counted_iterations : 0.0,
             i + 1 < b.counter_keys.len ? ", " : "\n");
  }
  if (b.metric_keys.len) {
    printf("    ");
    for (u32 i = 0; i < b.metric_keys.len; i++)
      printf(!strcmp(b.metric_units[i], "B") ? "%s %.0f%s%s%s" : "%s %.6g%s%s%s",
             b.metric_keys[i], b.metric_values[i], b.metric_units[i][0] ? " " : "", b.metric_units[i],
             i + 1 < b.metric_keys.len ? ", " : "\n");
  }
  printf("    memory: heap %.2f MB, arenas %.2f MB, process %.2f MB private resident, %.2f MB commit\n",
         (f64)b.mem_heap / 1048576.0, (f64)b.mem_arenas / 1048576.0, (f64)b.mem_private / 1048576.0,
         (f64)b.mem_commit / 1048576.0);
  fflush(stdout);
}

bool write_json_line(const String& o) {
  FILE* f = fopen(g_opt.json, "ab");
  if (!f) {
    fprintf(stderr, "cannot open %s\n", g_opt.json);
    return false;
  }
  fwrite(o.str().ptr, 1, o.len(), f);
  fclose(f);
  return true;
}

// A case that cannot run here (no such device): a record of its own, so a runner reading the JSON
// lines sees the case and why it did not run, and keeps it out of its numbers.
void report_skip_json(const Bench& b) {
  if (!g_opt.json) return;
  String o;
  o.append("{\"bench\":");
  json_str(o, cstr(g_opt.exe));
  o.append(",\"case\":");
  json_str(o, cstr(b.name));
  o.appendf(",\"commit\":\"%s\",\"os\":\"%s\",\"skipped\":", IW_BENCH_COMMIT, os_name());
  json_str(o, cstr(b.skipped));
  o.append("}\n");
  write_json_line(o);
}

void report_json(const Bench& b, const String& top) {
  if (!g_opt.json) return;
  const Machine& m = machine();
  String o;
  o.append("{\"bench\":");
  json_str(o, cstr(g_opt.exe));
  o.append(",\"case\":");
  json_str(o, cstr(b.name));
  char when[32] = {};
  time_t now = time(nullptr);
  struct tm lt;
#if IW_OS_WINDOWS
  localtime_s(&lt, &now);
#else
  localtime_r(&now, &lt);
#endif
  strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%S", &lt);
  o.appendf(",\"date\":\"%s\",\"commit\":\"%s\",\"dirty\":%s,\"config\":\"%s\",\"os\":\"%s\",\"host\":", when, IW_BENCH_COMMIT,
            IW_DIRTY ? "true" : "false", IW_DEBUG ? "debug" : "release", os_name());
  json_str(o, m.host.str());
  o.append(",\"cpu\":");
  json_str(o, m.cpu.str());
  o.appendf(",\"power\":\"%s\"", m.power);
  if (g_opt.under_load) o.append(",\"timing_note\":\"provisional (machine under load)\"");
  o.appendf(",\"ns\":{\"median\":%.4g,\"min\":%.4g,\"p10\":%.4g,\"p90\":%.4g,\"mean\":%.4g},\"noise\":%.4f,\"samples\":%u,"
            "\"iterations\":%llu,\"alloc_scope\":\"calling_thread\",\"allocs\":%.3f",
            b.stats.median, b.stats.min, b.stats.p10, b.stats.p90, b.stats.mean, b.stats.noise, b.stats.samples,
            (unsigned long long)b.stats.iterations, b.stats.allocs);
  o.append(",\"counters\":{");
  for (u32 i = 0; i < b.counter_keys.len; i++) {
    if (i) o.append(',');
    json_str(o, cstr(b.counter_keys[i]));
    o.appendf(":%.6g", b.counted_iterations ? b.counter_sums[i] / (f64)b.counted_iterations : 0.0);
  }
  o.append("},\"metrics\":{");
  for (u32 i = 0; i < b.metric_keys.len; i++) {
    if (i) o.append(',');
    json_str(o, cstr(b.metric_keys[i]));
    o.appendf(!strcmp(b.metric_units[i], "B") ? ":%.0f" : ":%.6g", b.metric_values[i]);
  }
  o.append('}');
  o.appendf(",\"mem\":{\"heap\":%llu,\"arenas\":%llu,\"private_ws\":%llu,\"commit\":%llu}", (unsigned long long)b.mem_heap,
            (unsigned long long)b.mem_arenas, (unsigned long long)b.mem_private, (unsigned long long)b.mem_commit);
  if (b.sampled.samples) {
    perf::SamplerStats ss = perf::sampler_stats();
    o.appendf(",\"sampled\":{\"scope\":\"whole_iteration\",\"median\":%.4g,\"paused_median\":%.4g,\"overhead\":%.4f,\"samples\":%llu,"
              "\"paused_us_per_sample\":%.2f}",
              b.sampled.median, b.sampling_base, b.sampling_base > 0 ? b.sampled.median / b.sampling_base - 1 : 0.0,
              (unsigned long long)ss.samples, ss.samples ? ss.paused_ms * 1e3 / (f64)ss.samples : 0.0);
  }
  if (top.len()) o.append(top.str());
  o.append("}\n");
  write_json_line(o);
}

bool write_file(const String& path, Str data) {
  bool ok = file_write(path.str(), data.ptr, data.len());
  if (!ok) fprintf(stderr, "cannot write %s\n", path.c_str());
  return ok;
}

}  // namespace harness_impl

using namespace harness_impl;

Register::Register(Case* c) {
  (g_last ? g_last->next : g_first) = c;
  g_last = c;
}

void Bench::count(const char* key, f64 v) {
  if (!counting) return;
  for (u32 i = 0; i < counter_keys.len; i++)
    if (counter_keys[i] == key || strcmp(counter_keys[i], key) == 0) {
      counter_sums[i] += v;
      return;
    }
  counter_keys.push(key);
  counter_sums.push(v);
}

void Bench::skip(const char* why) { skipped = why ? why : "skipped"; }

void Bench::metric(const char* key, f64 v, const char* unit) {
  for (u32 i = 0; i < metric_keys.len; i++)
    if (strcmp(metric_keys[i], key) == 0) {
      metric_values[i] = v;
      return;
    }
  metric_keys.push(key);
  metric_values.push(v);
  metric_units.push(unit ? unit : "");
}

TickScale g_ticks;

void calibrate_ticks() {
  // Ticks per nanosecond over 20 ms, and the median reading of an empty begin/end pair.
  u64 n0 = time_ns(), t0 = tick_begin();
  while (time_ns() - n0 < 20'000'000) {
  }
  u64 n1 = time_ns(), t1 = tick_end();
  Array<f64> empty;
  empty.reserve(2001);
  for (u32 i = 0; i < 2001; i++) {
    u64 a = tick_begin();
    __asm__ volatile("" ::: "memory");
    empty.push((f64)(tick_end() - a));
  }
  perf::sort(empty.data, empty.len, [](f64 x, f64 y) { return x < y; });
  g_ticks.overhead = empty[empty.len / 2];
  g_ticks.ns = t1 > t0 ? (f64)(n1 - n0) / (f64)(t1 - t0) : 1;
}

namespace harness_impl {

// One timed call of iter: the nanoseconds of its n iterations (what a steps() workload timed itself,
// else the whole call) and the heap allocations they made.
struct Timed {
  f64 ns;
  u64 allocs;
};
Timed timed(Bench::Iter iter, void* ctx, u64 n) {
  u64 a0 = heap_alloc_count();
  u64 a = time_ns();
  Bench::IterTime t = iter(ctx, n);
  u64 e = time_ns();
  return {t.ns >= 0 ? t.ns : (f64)(e - a), heap_alloc_count() - a0 - t.untimed_allocs};
}

}  // namespace harness_impl

// Warm-up, batch sizing and timed samples (see run in harness.h). Counters and heap allocations
// count the timed iterations only.
Stats Bench::time_loop(Iter iter, void* ctx, u64* batch_out) {
  // Warm-up: caches, branch predictors, page faults, lazily built tables, and the core's clock (at least
  // 100 ms busy: a core coming out of idle runs slower for a while). Counting stays as it was, so
  // the counters' keys are registered here, not by allocations inside the timed batches.
  bool was_counting = counting;
  u64 budget_ns = (u64)(seconds * 1e9);
  u64 t0 = time_ns();
  u64 warm = 0;
  do {
    iter(ctx, 1);
    warm++;
  } while (warm < 2 || (time_ns() - t0 < max<u64>(budget_ns / 10, 100'000'000) && warm < 100000));
  f64 est = (f64)(time_ns() - t0) / (f64)warm;
  u64 batch = est >= 200e3 ? 1 : (u64)ceil(200e3 / max(est, 1.0));
  // Timed samples, with the counters and heap allocations of exactly these iterations.
  if (was_counting) {
    for (f64& s : counter_sums) s = 0;
    counted_iterations = 0;
  }
  counting = was_counting;
  Array<f64> samples;
  samples.reserve(4096);
  u64 iterations = 0;
  u64 allocs = 0;  // inside the batches only (the sample list itself grows between them)
  u64 start = time_ns();
  for (;;) {
    harness_impl::Timed t = harness_impl::timed(iter, ctx, batch);
    u64 e = time_ns();
    allocs += t.allocs;
    samples.push(t.ns / (f64)batch);
    iterations += batch;
    if (was_counting) counted_iterations += batch;
    u32 n = samples.len;
    if (repeat) {
      if (n >= repeat) break;
      continue;
    }
    if (e - start >= budget_ns && n >= 3) break;
    if (n >= 100000) break;
    if (n >= 10 && n % 5 == 0) {
      Stats s = summarize(samples);
      f64 se = 1.2533 * s.noise / sqrt((f64)n);  // relative standard error of the median
      if (se < 0.005 && e - start >= budget_ns / 4) break;
    }
  }
  Stats st = summarize(samples);
  st.iterations = iterations;
  st.allocs = (f64)allocs / (f64)iterations;
  *batch_out = batch;
  return st;
}

void Bench::run_impl(Iter iter, void* ctx) {
  IW_CHECK(!ran);
  ran = true;
  if (smoke) {
    iter(ctx, 3);
    return;
  }
  counting = true;
  u64 batch = 1;
  stats = time_loop(iter, ctx, &batch);
  counting = false;
  after_run(iter, ctx, batch);
}

void Bench::pair_impl(bool same, Iter ia, void* ca, Iter ih, void* ch) {
  IW_CHECK(!ran);
  IW_CHECK(abs_ops >= 1 && hand_ops >= 1);
  ran = true;
  metric("identical", same ? 1 : 0);
  if (!same) fail("the two sides' outputs differ: the tax is not comparable until they match");
  if (smoke) {
    for (u32 i = 0; i < 3; i++) {
      ia(ca, 1);
      ih(ch, 1);
    }
    return;
  }
  // Warm-up as time_loop's, both sides alternating; counters register their keys on the
  // abstraction's side here (the hand side counts nothing).
  u64 budget_ns = (u64)(seconds * 1e9);
  u64 t0 = time_ns(), warm = 0;
  f64 ta = 0, th = 0;
  for (;;) {
    counting = true;
    u64 a = time_ns();
    ia(ca, 1);
    u64 m = time_ns();
    counting = false;
    ih(ch, 1);
    u64 e = time_ns();
    ta += (f64)(m - a);  // wall time (with untimed steps): it sizes the batches
    th += (f64)(e - m);
    warm++;
    if (warm >= 2 && (e - t0 >= max<u64>(budget_ns / 10, 100'000'000) || warm >= 100000)) break;
  }
  auto batch_for = [](f64 est) { return est >= 200e3 ? (u64)1 : (u64)ceil(200e3 / max(est, 1.0)); };
  u64 batch_a = batch_for(ta / (f64)warm), batch_h = batch_for(th / (f64)warm);
  for (f64& s : counter_sums) s = 0;
  counted_iterations = 0;
  // Alternating samples: each pair of neighbouring samples ran under the same machine load, so
  // their ratio is steadier than the ratio of two separately timed medians.
  Array<f64> sa, sh, ratio;
  sa.reserve(4096);
  sh.reserve(4096);
  ratio.reserve(4096);
  u64 allocs_a = 0, allocs_h = 0, iters_a = 0, iters_h = 0;
  u64 start = time_ns();
  for (;;) {
    counting = true;
    harness_impl::Timed ta = harness_impl::timed(ia, ca, batch_a);
    allocs_a += ta.allocs;
    counting = false;
    counted_iterations += batch_a;
    harness_impl::Timed th = harness_impl::timed(ih, ch, batch_h);
    u64 f = time_ns();
    allocs_h += th.allocs;
    f64 va = ta.ns / (f64)(batch_a * abs_ops), vh = th.ns / (f64)(batch_h * hand_ops);
    sa.push(va);
    sh.push(vh);
    ratio.push(vh > 0 ? va / vh : 0);
    iters_a += batch_a;
    iters_h += batch_h;
    u32 n = sa.len;
    if (repeat) {
      if (n >= repeat) break;
      continue;
    }
    if (f - start >= 2 * budget_ns && n >= 3) break;
    if (n >= 100000) break;
    if (n >= 10 && n % 5 == 0 && f - start >= budget_ns / 2) {
      Stats x = summarize(sa), y = summarize(sh);
      f64 k = 1.2533 / sqrt((f64)n);  // relative standard error of a median per unit of noise
      if (k * x.noise < 0.005 && k * y.noise < 0.005) break;
    }
  }
  stats = summarize(sa);
  stats.iterations = iters_a;
  stats.allocs = (f64)allocs_a / (f64)(iters_a * abs_ops);
  hand = summarize(sh);
  hand.iterations = iters_h;
  hand.allocs = (f64)allocs_h / (f64)(iters_h * hand_ops);
  if (abs_ops != 1 || hand_ops != 1) {
    metric("abs_ops", abs_ops);
    metric("hand_ops", hand_ops);
  }
  Stats r = summarize(ratio);
  metric("tax_x", r.median, "x");  // paired: each ratio's two samples saw the same load
  metric("tax_p10", r.p10, "x");
  metric("tax_p90", r.p90, "x");
  metric("hand_ns", hand.median, "ns");
  metric("hand_p10", hand.p10, "ns");
  metric("hand_p90", hand.p90, "ns");
  metric("hand_noise", hand.noise);
  metric("hand_allocs", hand.allocs);
  metric("extra_allocs", stats.allocs - hand.allocs);
  after_run(ia, ca, batch_a);
}

void Bench::after_run(Iter iter, void* ctx, u64 batch) {
  u64 budget_ns = (u64)(seconds * 1e9);
  mem_heap = heap_use().live;
  mem_arenas = arena_committed_bytes();
  perf::MemoryTotals mt = perf::memory_totals();
  mem_private = mt.private_resident;
  mem_commit = mt.commit;
  if (mem_report_path.len()) {
    perf::ProcessMemory* pm = heap_new<perf::ProcessMemory>();
    perf::process_memory(pm);
    String o;
    o.appendf("== %s\n", name);
    perf::process_memory_report(*pm, &o);
    HeapUse hu = heap_use();
    o.appendf("Ours: heap %.2f MB in blocks (%.2f MB held%s), arenas %.2f MB committed (peak %.2f MB)\n\n", (f64)hu.live / 1048576.0,
              (f64)hu.committed / 1048576.0, hu.exact ? "" : ", the C heap of the whole process",
              (f64)arena_committed_bytes() / 1048576.0, (f64)arena_peak_committed_bytes() / 1048576.0);
    heap_delete(pm);
    if (FILE* f = fopen(mem_report_path.c_str(), "ab")) {
      fwrite(o.str().ptr, 1, o.len(), f);
      fclose(f);
    }
  }

  // Profiled pass: a Chrome trace of a few iterations.
  if (profile_path.len()) {
    profile_reset();
    profile_thread_name("bench");
    profile_begin();
    u64 p0 = time_ns();
    for (u32 k = 0; k < 200 && (k == 0 || time_ns() - p0 < 250'000'000); k++) {
      IW_ZONE("whole iteration");
      iter(ctx, 1);
    }
    profile_end();
    if (profile_write_chrome(profile_path.str())) printf("    trace: %s\n", profile_path.c_str());
    else fprintf(stderr, "cannot write %s\n", profile_path.c_str());
    profile_reset();
  }

  // Sampled pass: as long as the timed one (at least a second, for enough samples).
  if (sample_path.len()) {
    String err;
    if (!perf::sampler_start({.hz = hz}, &err)) {
      fprintf(stderr, "sampler: %s\n", err.c_str());
      return;
    }
    // Stretches of 20 ms alternate between sampled and paused (the sampler's timer still running),
    // so the two medians compare under the same conditions: their ratio is what sampling costs.
    Array<f64> ss, ps;
    u64 s0 = time_ns(), iters = 0, until = 2 * max<u64>(budget_ns, 1'000'000'000);
    for (u32 stretch = 0; time_ns() - s0 < until || ss.len < 3 || ps.len < 3; stretch++) {
      bool on = stretch % 2 == 0;
      perf::sampler_pause(!on);
      u64 end = time_ns() + 20'000'000;
      do {
        (on ? ss : ps).push(profile_iteration_ns(iter, ctx, batch, time_ns));
        if (on) iters += batch;
      } while (time_ns() < end);
    }
    perf::sampler_stop();
    sampled = summarize(ss);
    sampled.iterations = iters;
    sampling_base = summarize(ps).median;
  }
}

u64 private_bytes() {
#if IW_OS_WINDOWS
  struct Counters {
    DWORD cb, PageFaultCount;
    SIZE_T PeakWorkingSetSize, WorkingSetSize, QuotaPeakPagedPoolUsage, QuotaPagedPoolUsage, QuotaPeakNonPagedPoolUsage,
        QuotaNonPagedPoolUsage, PagefileUsage, PeakPagefileUsage, PrivateUsage;
  };
  using Fn = BOOL(WINAPI*)(HANDLE, void*, DWORD);
  static Fn get = (Fn)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "K32GetProcessMemoryInfo");
  Counters c = {};
  c.cb = sizeof c;
  return get && get(GetCurrentProcess(), &c, sizeof c) ? (u64)c.PrivateUsage : 0;
#elif IW_OS_LINUX
  // Resident anonymous memory (RssAnon): what the process wrote, like private bytes.
  Array<u8> d;
  if (!perf::sampler_impl::read_stream("/proc/self/status", &d)) return 0;
  Str s((const char*)d.data, d.len);
  isize at = find(s, Str("RssAnon:"));
  return at < 0 ? 0 : (u64)strtoull(s.ptr + at + 8, nullptr, 10) * 1024;
#else
  task_vm_info_data_t info;
  mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
  return task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &n) == KERN_SUCCESS ? (u64)info.phys_footprint : 0;
#endif
}

// Writes the sampled pass's profile next to path: .folded, .html (flame graph), .lines.txt; returns
// the JSON fragment of the top self functions for the report.
String write_sampled(const Bench& b) {
  String top;
  String folded, err;
  folded.appendf("# bench %s\n# case %s\n# commit %s\n# scope whole_iteration\n# iterations %llu\n# ns_per_iteration %.6g\n", g_opt.exe, b.name,
                 IW_BENCH_COMMIT, (unsigned long long)b.sampled.iterations, b.sampled.median);
  bool ok = perf::sampler_fold(&folded, "iw::bench::Bench::after_run", &err);  // stacks start at the iterations
  if (!ok) fprintf(stderr, "sampler: %s\n", err.c_str());
  String path = output_path(b.sample_path.c_str(), b.name, ".folded");
  write_file(path, folded.str());
  perf::Flame f;
  perf::flame_add(&f, folded.str());
  String html;
  String title;
  title.appendf("%s: %s (whole iteration)", g_opt.exe, b.name);
  perf::flame_html(&html, f, title.str());
  String hpath = output_path(b.sample_path.c_str(), b.name, ".html");
  write_file(hpath, html.str());
  String lines;
  perf::sampler_hot_lines(&lines, 60);
  String lpath = output_path(b.sample_path.c_str(), b.name, ".lines.txt");
  write_file(lpath, lines.str());
  perf::SamplerStats ss = perf::sampler_stats();
  char med[32], smed[32];
  print_time(med, sizeof med, b.stats.median);
  print_time(smed, sizeof smed, b.sampled.median);
  char base[32];
  print_time(base, sizeof base, b.sampling_base);
  printf("    sampled whole iteration: %llu samples, %.1f us paused per sample; median %s while sampling, %s in the paused stretches "
         "(overhead %+.1f%%; %s in the timed pass)\n",
         (unsigned long long)ss.samples, ss.samples ? ss.paused_ms * 1e3 / (f64)ss.samples : 0.0, smed, base,
         b.sampling_base > 0 ? 100 * (b.sampled.median - b.sampling_base) / b.sampling_base : 0.0, med);
  printf("    flame graph: %s\n", hpath.c_str());
  Array<perf::FlameEntry> fns;
  perf::flame_functions(f, &fns);
  f64 all = f.nodes[0].value;
  printf("    top self:");
  top.append(",\"top_self\":[");
  for (u32 i = 0; i < fns.len && i < 8; i++) {
    f64 pct = all > 0 ? 100 * fns[i].self / all : 0;
    if (i < 5) printf("%s %.1f%% %.*s", i ? "," : "", pct, (int)fns[i].name.len(), fns[i].name.ptr);
    if (i) top.append(',');
    top.append('[');
    json_str(top, fns[i].name);
    top.appendf(",%.2f]", pct);
  }
  top.append(']');
  printf("\n");
  return top;
}

int main(int argc, char** argv) {
  // The executable's name without directory and extension.
  {
    Str a = cstr(argv[0]);
    for (usize i = a.len(); i-- > 0;)
      if (a.ptr[i] == '/' || a.ptr[i] == '\\') {
        a = sub(a, i + 1);
        break;
      }
    if (ends_with(a, ".exe")) a = {a.ptr, a.len() - 4};
    snprintf(g_opt.exe, sizeof g_opt.exe, "%.*s", (int)a.len(), a.ptr);
  }
  for (int i = 1; i < argc; i++) {
    Str arg = cstr(argv[i]);
    bool more = i + 1 < argc;
    if (arg == "--filter" && more) {
      Str list = cstr(argv[++i]);
      for (usize at = 0; at <= list.len();) {
        isize c = find(list, ',', at);
        usize e = c < 0 ? list.len() : (usize)c;
        if (e > at) g_opt.filters.push(sub(list, at, e - at));
        at = e + 1;
      }
    } else if (arg == "--repeat" && more) {
      g_opt.repeat = (u32)atoi(argv[++i]);
    } else if (arg == "--seconds" && more) {
      g_opt.seconds = atof(argv[++i]);
    } else if (arg == "--json" && more) {
      g_opt.json = argv[++i];
    } else if (arg == "--profile" && more) {
      g_opt.profile = argv[++i];
    } else if (arg == "--sample" && more) {
      g_opt.sample = argv[++i];
    } else if (arg == "--mem-report" && more) {
      g_opt.mem_report = argv[++i];
    } else if (arg == "--hz" && more) {
      g_opt.hz = (u32)max(1, atoi(argv[++i]));
    } else if (arg == "--no-pin") {
      g_opt.pin = false;
    } else if (arg == "--under-load") {
      g_opt.under_load = true;
    } else if (arg == "--smoke") {
      g_opt.smoke = true;
    } else if (arg == "--list") {
      g_opt.list = true;
    } else if (arg.len() && arg.ptr[0] != '-') {
      g_opt.filters.push(arg);  // bare words filter too
    } else {
      fprintf(stderr,
              "usage: %s [--filter a,b] [--repeat N] [--seconds S] [--smoke] [--json out.jsonl] [--profile trace.json]\n"
              "       [--sample out] [--hz N] [--mem-report out.txt] [--no-pin] [--under-load] [--list]\n",
              g_opt.exe);
      return 2;
    }
  }
  for (Case* c = g_first; c; c = c->next) g_opt.selected += selected(*c);
  if (g_opt.list) {
    for (Case* c = g_first; c; c = c->next) printf("%s\n", c->name);
    return 0;
  }
  if (!g_opt.selected) {
    fprintf(stderr, "%s: no case matches the filter\n", g_opt.exe);
    return 2;
  }
  u32 cores = g_opt.pin && !g_opt.smoke ? pin_thread() : 0;
  int status = 0;
  if (!g_opt.smoke)
    printf("%s (%s, %s, %s, power %s, %s)\n", g_opt.exe, IW_DEBUG ? "debug: numbers are not meaningful" : "release",
           IW_BENCH_COMMIT, machine().cpu.c_str(), machine().power, cores ? "pinned to the fastest cores" : "not pinned");
  if (g_opt.under_load && !g_opt.smoke) puts("Timings: provisional (machine under load)");
  for (Case* c = g_first; c; c = c->next) {
    if (!selected(*c)) continue;
    Bench* b = heap_new<Bench>();
    b->name = c->name;
    b->seconds = g_opt.seconds;
    b->repeat = g_opt.repeat;
    b->smoke = g_opt.smoke;
    b->hz = g_opt.hz;
    if (!g_opt.smoke && g_opt.profile) b->profile_path = output_path(g_opt.profile, c->name, ".json");
    if (!g_opt.smoke && g_opt.sample) b->sample_path.append(cstr(g_opt.sample));
    if (!g_opt.smoke && g_opt.mem_report) b->mem_report_path.append(cstr(g_opt.mem_report));
    c->fn(*b);
    if (b->work_error) {
      fprintf(stderr, "case %s did not do the expected work: %s\n", c->name, b->work_error);
      heap_delete(b);
      return 1;
    }
    if (b->skipped) {
      printf("%-40s skipped: %s\n", c->name, b->skipped);
      if (!g_opt.smoke) report_skip_json(*b);
      heap_delete(b);
      continue;
    }
    if (!b->ran) {
      fprintf(stderr, "%s: the case never called run()\n", c->name);
      return 1;
    }
    if (b->failed) {
      fprintf(stderr, "%s: FAILED: %s\n", c->name, b->failed);
      status = 1;
    }
    if (g_opt.smoke) {
      printf("%s: %s\n", c->name, b->failed ? "FAILED" : "ok");
    } else {
      report_text(*b);
      String top;
      if (b->sampled.samples) top = write_sampled(*b);
      report_json(*b, top);
    }
    heap_delete(b);
  }
  return status;
}

}  // namespace iw::bench

int main(int argc, char** argv) { return iw::bench::main(argc, argv); }
