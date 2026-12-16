#pragma once
// Profiler zones: named time ranges, nested per thread, recorded while profiling is on and written as
// a Chrome trace (JSON). edge://tracing, chrome://tracing and ui.perfetto.dev show it as a flame
// chart per thread, with counter tracks below. Zones are compiled into every build and cost one
// predictable branch while profiling is off, so they mark the frame pipeline's stages and the hot
// functions of the modules:
//
//   void layout(Document* doc, const LayoutContext& ctx) {
//     IW_ZONE("layout");
//     ...
//   }
//
//   profile_begin();                     // record from now on (the zones of every thread)
//   run_frames();
//   profile_end();
//   profile_write_chrome("trace.json");  // profile_reset() drops the events
//
// Names must outlive the profile (string literals): events keep the pointer. Recording a zone costs
// two clock reads and two 32-byte stores into a per-thread buffer of reserved virtual memory, so it
// allocates nothing from the heap (heap_alloc_count() stays unchanged). A zone entered while
// profiling was off records nothing, even when profiling turns on before it ends: begin and end
// events always pair up.
//
// The sampling profiler (perf/sampler.h) is the other half: where the time goes inside the zones,
// without instrumentation.
#include "base/memory.h"
#include "base/str.h"

namespace iw {

namespace profile_detail {
extern bool g_on;
}

// Profiling is on (cheap: a relaxed load).
IW_INLINE bool profile_on() { return __atomic_load_n(&profile_detail::g_on, __ATOMIC_RELAXED); }

// Starts recording the zones and counters of every thread. False when already recording.
bool profile_begin();
// Stops recording; the events stay until profile_reset or the next profile_begin.
void profile_end();
// Drops the recorded events (their memory stays reserved for the next profile).
void profile_reset();

void profile_zone_begin(const char* name);
void profile_zone_end();
// A counter track sample ("C" event): the counter has this value from now on. Records only while
// profiling is on.
void profile_counter(const char* name, f64 value);
// Names the calling thread in traces ("main", "gpu device"...). Call any time.
void profile_thread_name(const char* name);
// The calling thread is ending (thread_start's threads call it): its log's slot (64 in all) goes to
// a later thread once its events are no longer part of the profile (after profile_reset or the next
// profile_begin), so threads that come and go do not use the slots up.
void profile_thread_exit();

struct ProfileStats {
  u64 events = 0;  // recorded since profile_begin
  u64 bytes = 0;   // their memory
  u32 threads = 0; // threads that recorded something
};
ProfileStats profile_stats();

// Writes the recorded events as Chrome trace JSON (times in us from profile_begin, ns precision).
// Zones still open are closed at the time of the last event. False when the file cannot be written.
bool profile_write_chrome(Str path);

// A scoped zone (IW_ZONE). `on` remembers whether the begin was recorded, so the end matches it.
struct ProfileZone {
  bool on;
  IW_INLINE explicit ProfileZone(const char* name) : on(profile_on()) {
    if (IW_UNLIKELY(on)) profile_zone_begin(name);
  }
  IW_INLINE ~ProfileZone() {
    if (IW_UNLIKELY(on)) profile_zone_end();
  }
  ProfileZone(const ProfileZone&) = delete;
  ProfileZone& operator=(const ProfileZone&) = delete;
};

}  // namespace iw

#define IW_ZONE_JOIN2(a, b) a##b
#define IW_ZONE_JOIN(a, b) IW_ZONE_JOIN2(a, b)
// A zone from here to the end of the scope. name: a string literal.
#define IW_ZONE(name) const ::iw::ProfileZone IW_ZONE_JOIN(iw_zone_, __LINE__)(name)
