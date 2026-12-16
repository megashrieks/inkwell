#pragma once
#include "ui/runtime.h"

namespace playground {

enum class SmokeStep { More, Done, Closed };

// A stopped message pump is cancellation, not successful settling, even if the window still exists.
template<typename Pump, typename Step> bool smoke_loop(iw::u64 until, Pump pump, Step step) {
  while (iw::time_ns() < until) {
    if (!pump()) return false;
    SmokeStep result = step();
    if (result != SmokeStep::More) return result == SmokeStep::Done;
  }
  return true;
}

inline void smoke_append_stages(iw::String& out, const iw::ui::FrameStats& f) {
  if (f.timed)
    out.appendf(" (render %.2f style %.2f layout %.2f paint %.2f)", f.render_ms, f.style_ms, f.layout_ms, f.paint_ms);
}

}  // namespace playground
