#pragma once
// Performance instrumentation (port of inkwell-ts perf.ts). Every instrumented site checks
// g_perf_on first, so with tracing off the cost is one predictable branch.
//
// - Counters: cumulative operation counts. The model's own sites use Counter (model.h); other
//   modules register named counters once (perf_counter_id) and add to them.
// - Spans: nested timings (PerfScope) grouped into frames. A frame is a root span, usually one user
//   action (a keystroke, a click), and records the counters incremented while it was open and its
//   child spans, which makes wasted work visible.
//
// Single-threaded like the rest of the model: trace from the thread that edits.
#include "model/model.h"

namespace iw::model {

constexpr u32 kPerfMaxCounters = 64;  // Counter values first, then registered names
constexpr u32 kPerfMaxFrames = 200;   // root frames kept (oldest dropped first)
constexpr u32 kPerfMaxChildren = 32;  // child spans recorded per frame (the rest still count in the stats)

struct PerfSpanStat {
  const char* name;
  u32 count;
  f64 total_ms, max_ms, last_ms;
};

struct PerfChild {
  const char* name;
  u32 depth;  // 1 for direct children of the frame
  f64 start_ms;
  f64 duration_ms;
};

struct PerfFrame {
  const char* name;
  f64 start_ms;     // since the tracer was enabled
  f64 duration_ms;
  u32 child_count;  // recorded children (at most kPerfMaxChildren)
  PerfChild children[kPerfMaxChildren];
  u64 counters[kPerfMaxCounters];  // incremented while the frame was open
};

using PerfFrameListener = void (*)(const PerfFrame& frame, void* user);

// Turns tracing on or off (off also drops open spans).
void perf_enable(bool on = true);
// Clears counters, span statistics and recorded frames.
void perf_reset();

// A counter id for a name (a string literal or other static string); the same id for the same text.
// Returns kPerfMaxCounters when the table is full (adding to it is then ignored).
u32 perf_counter_id(const char* name);
IW_INLINE void perf_add(u32 id, u64 n = 1) {
  if (IW_UNLIKELY(g_perf_on) && id < kPerfMaxCounters) g_perf_counts[id] += n;
}
u64 perf_counter(u32 id);
const char* perf_counter_name(u32 id);
u32 perf_counter_count();  // ids in use

void perf_begin_slow(const char* name);
void perf_end_slow();
// Opens a span (name: a static string). Spans nest; a span opened with none open starts a frame.
IW_INLINE void perf_begin(const char* name) {
  if (IW_UNLIKELY(g_perf_on)) perf_begin_slow(name);
}
IW_INLINE void perf_end() {
  if (IW_UNLIKELY(g_perf_on)) perf_end_slow();
}
struct [[nodiscard]] PerfScope {
  bool open;
  explicit PerfScope(const char* name) : open(g_perf_on) {
    if (IW_UNLIKELY(open)) perf_begin_slow(name);
  }
  ~PerfScope() {
    if (IW_UNLIKELY(open && g_perf_on)) perf_end_slow();
  }
  PerfScope(const PerfScope&) = delete;
  PerfScope& operator=(const PerfScope&) = delete;
};

// Statistics per span name, in first-seen order.
Slice<const PerfSpanStat> perf_spans();
// The recorded frames, oldest first (index 0 .. count-1).
u32 perf_frame_count();
const PerfFrame& perf_frame(u32 i);
// Called with every completed frame (one listener; null removes it).
void perf_on_frame(PerfFrameListener listener, void* user = nullptr);

}  // namespace iw::model
