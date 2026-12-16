#pragma once
#include "platform/platform.h"

namespace iw::platform::ime_detail {
// One synchronous native result. Only the UI dispatcher interprets its consumer snapshot.
struct Batch {
  const void* consumer = nullptr;
  void* owner = nullptr;
  u64 generation = 0;
};
struct Emission {
  const Event* event;
  Batch* batch;
  bool first;
  u64 sequence;
  Emission* previous;
  void* client = nullptr;
  u32 slot = 0;
  void (*end)(void*, u32) = nullptr;
  bool completed = false;
};
inline thread_local Emission* emission = nullptr;
struct Scope {
  Emission marker;
  Scope(const Event& e, Batch* batch = nullptr, bool first = false, u64 sequence = 0)
      : marker{&e, batch, first, sequence, emission} { emission = &marker; }
  ~Scope() {
    if (marker.end) marker.end(marker.client, marker.slot);
    emission = marker.previous;
  }
};
inline bool matches(const Event& e) {
  return emission && e.kind == EventKind::Text &&
         (emission->event == &e || (e.text.ptr && emission->event->text.ptr == e.text.ptr));
}
#if IW_OS_WINDOWS
bool live_sequence(u64 sequence);
#else
inline bool live_sequence(u64) { return false; }
#endif
}  // namespace iw::platform::ime_detail
