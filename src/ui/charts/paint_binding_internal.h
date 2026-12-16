#pragma once
#include "ui/paint.h"

namespace iw::text { struct GlyphAtlas; }

namespace iw::ui::charts::detail {
// Reserved icon leaf. The chart component owns both the binding and the mask;
// ordinary elements, windows and icon draws need no chart state.
constexpr u32 kChartMaskIcon = 0xfffe0001u;
struct ChartMaskBinding {
  void (*paint_mask)(ChartMaskBinding*, const ContentPaint&, text::GlyphAtlas*, Color);
};
}  // namespace iw::ui::charts::detail
