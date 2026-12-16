#pragma once
#include "ui/paint.h"

namespace iw::ui::paint_detail {
// A real pointer enters, presses, or rests at a frame boundary. Unrelated queries
// must not evict this point. A return move can identify its alternating partner.
void anchor_pointer(Document* doc, V2 pos);
HitResult pointer_hit(Document* doc, V2 pos, V2 previous, u64 now);
// A primary press at pos on scroller's rail in axis lands on a visible Jump marker (scrollbar_markers)
// outside the thumb: true with the scroll offset along axis that centers the marker's range.
// Without any markers in the document it returns false before any work.
bool marker_jump(Document* doc, Element* scroller, u32 axis, V2 pos, u64 now, f32* offset);
// Whether scroller has scrollbar_painters: their pixels follow ScrollbarPartPaint::state, so a
// hover change (scrollbar_hover_axis) repaints its tracks. One bit test.
bool rail_painters(const Element* scroller);
}
