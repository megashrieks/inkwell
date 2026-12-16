#include "model/perf.h"

namespace iw::model {

static_assert(sizeof(g_perf_counts) == kPerfMaxCounters * sizeof(u64), "g_perf_counts holds every counter");

namespace {

constexpr u32 kMaxDepth = 64;

struct OpenSpan {
  const char* name;
  u64 start;
  u32 child;  // recorded child slot, or ~0u
};

struct PerfState {
  const char* names[kPerfMaxCounters] = {};
  u32 name_count = 0;
  Array<PerfSpanStat> spans;
  PerfFrame* frames = nullptr;  // ring of kPerfMaxFrames, allocated on first use
  u32 first = 0, len = 0;
  PerfFrame current;  // the open frame
  u64 frame_start_counts[kPerfMaxCounters] = {};
  OpenSpan stack[kMaxDepth];
  u32 depth = 0;
  u64 epoch = 0;
  PerfFrameListener listener = nullptr;
  void* user = nullptr;

  ~PerfState() { heap_free(frames); }
};

PerfState& state() {
  static PerfState s;
  if (!s.name_count) {
    // The model's own counters (Counter order).
    s.names[(u32)Counter::Node] = "model.node";
    s.names[(u32)Counter::Chunk] = "model.chunk";
    s.names[(u32)Counter::Resolve] = "model.resolve";
    s.names[(u32)Counter::StateApply] = "state.apply";
    s.names[(u32)Counter::TextBytes] = "model.text_bytes";
    s.name_count = (u32)Counter::Count;
  }
  return s;
}

f64 ms_between(u64 a, u64 b) { return (f64)(b - a) * 1e-6; }

}  // namespace

void perf_enable(bool on) {
  PerfState& p = state();
  if (on && !p.epoch) p.epoch = time_ns();
  g_perf_on = on;
  if (!on) p.depth = 0;
}

void perf_reset() {
  PerfState& p = state();
  memset(g_perf_counts, 0, sizeof g_perf_counts);
  p.spans.clear();
  p.first = p.len = 0;
  p.depth = 0;
}

u32 perf_counter_id(const char* name) {
  PerfState& p = state();
  for (u32 i = 0; i < p.name_count; i++)
    if (p.names[i] == name || strcmp(p.names[i], name) == 0) return i;
  if (p.name_count == kPerfMaxCounters) return kPerfMaxCounters;
  p.names[p.name_count] = name;
  return p.name_count++;
}

u64 perf_counter(u32 id) { return id < kPerfMaxCounters ? g_perf_counts[id] : 0; }
const char* perf_counter_name(u32 id) { return id < state().name_count ? state().names[id] : ""; }
u32 perf_counter_count() { return state().name_count; }

void perf_begin_slow(const char* name) {
  PerfState& p = state();
  if (p.depth >= kMaxDepth) {
    p.depth++;
    return;
  }
  u64 now = time_ns();
  u32 child = ~0u;
  if (p.depth == 0) {
    p.current.name = name;
    p.current.start_ms = ms_between(p.epoch, now);
    p.current.duration_ms = 0;
    p.current.child_count = 0;
    memcpy(p.frame_start_counts, g_perf_counts, sizeof g_perf_counts);
  } else if (p.current.child_count < kPerfMaxChildren) {
    child = p.current.child_count++;
    p.current.children[child] = {name, p.depth, ms_between(p.epoch, now), 0};
  }
  p.stack[p.depth++] = {name, now, child};
}

void perf_end_slow() {
  PerfState& p = state();
  if (p.depth == 0) return;
  if (--p.depth >= kMaxDepth) return;
  const OpenSpan& s = p.stack[p.depth];
  f64 ms = ms_between(s.start, time_ns());
  PerfSpanStat* stat = nullptr;
  for (PerfSpanStat& st : p.spans)
    if (st.name == s.name || strcmp(st.name, s.name) == 0) stat = &st;
  if (!stat) stat = &p.spans.push({s.name, 0, 0, 0, 0});
  stat->count++;
  stat->total_ms += ms;
  stat->max_ms = max(stat->max_ms, ms);
  stat->last_ms = ms;
  if (p.depth > 0) {
    if (s.child != ~0u) p.current.children[s.child].duration_ms = ms;
    return;
  }
  p.current.duration_ms = ms;
  for (u32 i = 0; i < kPerfMaxCounters; i++) p.current.counters[i] = g_perf_counts[i] - p.frame_start_counts[i];
  if (!p.frames) p.frames = (PerfFrame*)heap_alloc_zero(sizeof(PerfFrame) * kPerfMaxFrames);
  if (p.len == kPerfMaxFrames) {
    p.first = (p.first + 1) % kPerfMaxFrames;
    p.len--;
  }
  PerfFrame& slot = p.frames[(p.first + p.len++) % kPerfMaxFrames];
  slot = p.current;
  if (p.listener) p.listener(slot, p.user);
}

Slice<const PerfSpanStat> perf_spans() { return state().spans.slice(); }
u32 perf_frame_count() { return state().len; }

const PerfFrame& perf_frame(u32 i) {
  PerfState& p = state();
  IW_ASSERT(i < p.len);
  return p.frames[(p.first + i) % kPerfMaxFrames];
}

void perf_on_frame(PerfFrameListener listener, void* user) {
  state().listener = listener;
  state().user = user;
}

}  // namespace iw::model
