// Profiler zones (base/profile.h). Included by base.cpp, so every unity build has them.
#include "base/profile.h"

#include <stdio.h>

namespace iw {

namespace profile_detail {

bool g_on = false;

enum : u32 { PhaseBegin, PhaseEnd, PhaseCounter };

struct Event {
  u64 t;             // time_ns
  const char* name;  // null for zone ends
  f64 value;         // counters
  u32 phase;
  u32 pad;
};

struct alignas(64) ThreadLog {
  Arena events;  // Event array, contiguous
  u64 count = 0;
  u32 epoch = 0;  // the profile the events belong to
  u32 id = 0;     // tid in traces, 1-based
  bool lock = false;
  bool live = false;  // a thread records into it (else its thread ended: free once stale)
  char name[48] = {};
};

constexpr u32 kMaxThreads = 64;
ThreadLog g_threads[kMaxThreads];
u32 g_thread_count = 0;
u32 g_epoch = 0;         // latest profile epoch (guarded by g_lock)
u32 g_active_epoch = 0;  // recording epoch, or 0 while profiling is off
u64 g_t0 = 0;            // time_ns of profile_begin (guarded by g_lock)
u64 g_t1 = 0;            // time_ns of profile_end, 0 while recording (guarded by g_lock)
bool g_lock = false;     // lock order: g_lock before any ThreadLog::lock
thread_local ThreadLog* t_log = nullptr;

struct SpinGuard {
  bool* lock;
  IW_INLINE explicit SpinGuard(bool* l) : lock(l) {
    while (IW_UNLIKELY(__atomic_test_and_set(lock, __ATOMIC_ACQUIRE))) {
    }
  }
  IW_INLINE ~SpinGuard() { __atomic_clear(lock, __ATOMIC_RELEASE); }
};

// The calling thread's log, registered on first use: the slot of an ended thread whose events the
// profile no longer holds, else a new one. Null when every slot is taken.
ThreadLog* thread_log() {
  if (IW_LIKELY(t_log)) return t_log;
  SpinGuard lock(&g_lock);
  ThreadLog* l = nullptr;
  for (u32 i = 0; i < g_thread_count && !l; i++) {
    ThreadLog& s = g_threads[i];
    if (!s.live && (s.epoch != g_epoch || !s.count)) l = &s;
  }
  if (l) {
    SpinGuard log_lock(&l->lock);
    arena_reset(l->events, 0);
    l->count = 0;
    l->epoch = 0;
    l->name[0] = 0;
  } else {
    if (g_thread_count == kMaxThreads) return nullptr;
    l = &g_threads[g_thread_count++];
    l->id = g_thread_count;
  }
  if (!l->name[0]) snprintf(l->name, sizeof l->name, "thread %u", l->id);
  l->live = true;
  t_log = l;
  return l;
}

// Appends nothing once profile_end turned recording off: profile_end drains every ThreadLog::lock
// after clearing g_active_epoch, so no log grows after it returns (a trace export then reads still logs).
IW_INLINE void record(u32 phase, const char* name, f64 value) {
  ThreadLog* l = thread_log();
  if (IW_UNLIKELY(!l)) return;
  SpinGuard log_lock(&l->lock);
  u32 epoch = __atomic_load_n(&g_active_epoch, __ATOMIC_ACQUIRE);
  if (IW_UNLIKELY(!epoch)) return;
  if (l->epoch != epoch) {  // the first event of a new profile on this thread
    arena_reset(l->events, 0);
    l->count = 0;
    l->epoch = epoch;
  }
  Event* e = (Event*)arena_alloc(l->events, sizeof(Event), 8);
  e->t = time_ns();
  e->name = name;
  e->value = value;
  e->phase = phase;
  l->count++;
}

// Buffered file output.
struct Out {
  FILE* f = nullptr;
  char buf[1 << 16];
  usize n = 0;
  bool ok = true;
  void flush() {
    if (n && fwrite(buf, 1, n, f) != n) ok = false;
    n = 0;
  }
  void put(const char* s, usize len) {
    if (n + len > sizeof buf) flush();
    if (len > sizeof buf) {
      if (fwrite(s, 1, len, f) != len) ok = false;
      return;
    }
    memcpy(buf + n, s, len);
    n += len;
  }
  void puts(const char* s) { put(s, strlen(s)); }
  void printf(const char* fmt, ...) {
    char tmp[512];
    va_list args;
    va_start(args, fmt);
    int k = vsnprintf(tmp, sizeof tmp, fmt, args);
    va_end(args);
    if (k > 0) put(tmp, min((usize)k, sizeof tmp - 1));
  }
  void str(const char* s) {
    put("\"", 1);
    for (; *s; s++) {
      char c = *s;
      if (c == '"' || c == '\\') put("\\", 1);
      if ((u8)c < 0x20) continue;
      put(&c, 1);
    }
    put("\"", 1);
  }
};

FILE* open_write(Str path) {
#if IW_OS_WINDOWS
  ArenaScope scope(scratch());
  return _wfopen(utf8_to_wide(scratch(), path), L"wb");
#else
  char z[1024];
  if (path.empty() || path.len() >= sizeof z) return nullptr;
  memcpy(z, path.ptr, path.len());
  z[path.len()] = 0;
  return fopen(z, "wb");
#endif
}

}  // namespace profile_detail


bool profile_begin() {
  using namespace profile_detail;
  SpinGuard lock(&g_lock);
  if (__atomic_load_n(&g_on, __ATOMIC_RELAXED)) return false;
  if (++g_epoch == 0) g_epoch = 1;
  g_t0 = time_ns();
  g_t1 = 0;
  __atomic_store_n(&g_active_epoch, g_epoch, __ATOMIC_RELEASE);
  __atomic_store_n(&g_on, true, __ATOMIC_RELEASE);
  return true;
}

void profile_end() {
  using namespace profile_detail;
  SpinGuard lock(&g_lock);
  if (!__atomic_load_n(&g_on, __ATOMIC_RELAXED)) return;
  __atomic_store_n(&g_on, false, __ATOMIC_RELEASE);
  __atomic_store_n(&g_active_epoch, 0u, __ATOMIC_RELEASE);
  // A record that saw recording on finishes its event (a few ns); later ones see it off.
  for (u32 i = 0; i < g_thread_count; i++) {
    SpinGuard log_lock(&g_threads[i].lock);
  }
  g_t1 = time_ns();
}

void profile_reset() {
  using namespace profile_detail;
  SpinGuard lock(&g_lock);
  if (__atomic_load_n(&g_on, __ATOMIC_RELAXED)) {
    __atomic_store_n(&g_on, false, __ATOMIC_RELEASE);
    __atomic_store_n(&g_active_epoch, 0u, __ATOMIC_RELEASE);
    for (u32 i = 0; i < g_thread_count; i++) {
      SpinGuard log_lock(&g_threads[i].lock);
    }
    g_t1 = time_ns();
  }
  if (++g_epoch == 0) g_epoch = 1;  // logs reset on their next event; until then they belong to no profile
}

void profile_zone_begin(const char* name) {
  if (profile_on()) profile_detail::record(profile_detail::PhaseBegin, name, 0);
}

void profile_zone_end() {
  // A zone that outlives the profile is closed at export instead.
  if (profile_on()) profile_detail::record(profile_detail::PhaseEnd, nullptr, 0);
}

void profile_counter(const char* name, f64 value) {
  using namespace profile_detail;
  if (profile_on()) record(PhaseCounter, name, value);
}

void profile_thread_name(const char* name) {
  using namespace profile_detail;
  ThreadLog* l = thread_log();
  if (!l) return;
  SpinGuard log_lock(&l->lock);
  snprintf(l->name, sizeof l->name, "%s", name);
}

void profile_thread_exit() {
  using namespace profile_detail;
  ThreadLog* l = t_log;
  if (!l) return;
  SpinGuard lock(&g_lock);
  SpinGuard log_lock(&l->lock);
  l->live = false;
  t_log = nullptr;
}

ProfileStats profile_stats() {
  using namespace profile_detail;
  ProfileStats s;
  SpinGuard lock(&g_lock);
  for (u32 i = 0; i < g_thread_count; i++) {
    ThreadLog& l = g_threads[i];
    SpinGuard log_lock(&l.lock);
    u64 count = l.count;
#ifdef IW_TEST_PROFILE_AFTER_COUNT
    IW_TEST_PROFILE_AFTER_COUNT(count);
#endif
    if (l.epoch != g_epoch || !count) continue;
    s.events += count;
    s.bytes += count * sizeof(Event);
    s.threads++;
  }
  return s;
}

bool profile_write_chrome(Str path) {
  using namespace profile_detail;
  FILE* f = open_write(path);
  if (!f) return false;
  Out* o = heap_new<Out>();
  o->f = f;
  SpinGuard lock(&g_lock);
  u64 t0 = g_t0;
  auto ts = [&](u64 t) { return (f64)(i64)(t - t0) * 1e-3; };
  o->puts("{\"displayTimeUnit\":\"ns\",\"traceEvents\":[\n");
  o->puts("{\"name\":\"process_name\",\"ph\":\"M\",\"pid\":1,\"tid\":0,\"args\":{\"name\":\"inkwell\"}}");
  for (u32 i = 0; i < g_thread_count; i++) {
    ThreadLog& l = g_threads[i];
    u64 count = 0;
    u32 id = 0;
    char name[sizeof l.name];
    const Event* ev = nullptr;
    {
      SpinGuard log_lock(&l.lock);
      count = l.count;
#ifdef IW_TEST_PROFILE_AFTER_COUNT
      IW_TEST_PROFILE_AFTER_COUNT(count);
#endif
      if (l.epoch != g_epoch || !count) continue;
      id = l.id;
      ev = (const Event*)l.events.base;
      memcpy(name, l.name, sizeof name);
    }
    // g_lock stays held so g_active_epoch and slot reuse cannot change while exporting;
    // record() only appends past count inside the fixed virtual reservation at ev.
#ifdef IW_TEST_PROFILE_WRITING
    IW_TEST_PROFILE_WRITING();
#endif
    o->printf(",\n{\"name\":\"thread_name\",\"ph\":\"M\",\"pid\":1,\"tid\":%u,\"args\":{\"name\":", id);
    o->str(name);
    o->puts("}}");
    u32 depth = 0;
    u64 last = t0;
    for (u64 k = 0; k < count; k++) {
      const Event& e = ev[k];
      last = max(last, e.t);
      switch (e.phase) {
        case PhaseBegin:
          o->puts(",\n{\"ph\":\"B\",\"name\":");
          o->str(e.name);
          o->printf(",\"pid\":1,\"tid\":%u,\"ts\":%.3f}", id, ts(e.t));
          depth++;
          break;
        case PhaseEnd:
          if (!depth) break;  // its begin was in an earlier profile
          o->printf(",\n{\"ph\":\"E\",\"pid\":1,\"tid\":%u,\"ts\":%.3f}", id, ts(e.t));
          depth--;
          break;
        default:
          o->puts(",\n{\"ph\":\"C\",\"name\":");
          o->str(e.name);
          o->printf(",\"pid\":1,\"tid\":%u,\"ts\":%.3f,\"args\":{\"value\":%.9g}}", id, ts(e.t), e.value);
          break;
      }
    }
    u64 end = g_t1 ? max(g_t1, last) : last;
    for (; depth; depth--) o->printf(",\n{\"ph\":\"E\",\"pid\":1,\"tid\":%u,\"ts\":%.3f}", id, ts(end));
  }
  o->puts("\n]}\n");
  o->flush();
  bool ok = o->ok;
  if (fclose(f) != 0) ok = false;
  heap_delete(o);
  return ok;
}

}  // namespace iw
