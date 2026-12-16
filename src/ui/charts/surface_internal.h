#pragma once
#include "ui/paint.h"

namespace iw::ui::charts::detail {
// An opt-in chart texture on the image cache's current backend. Loss and
// detach invalidate the handle, not the retained chart pixels.
struct ChartSurface {
  Document* doc = nullptr;
  ChartSurface* next = nullptr;
  gpu::Texture texture = 0;
  i32 width = 0, height = 0;
  void bind(Document*);
  void release();
  gpu::Texture upload(Slice<const Color>, i32 w, i32 h, bool changed);
};
}
