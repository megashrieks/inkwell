#pragma once
#include "ui/scroll_snap_internal.h"

namespace iw::ui {
struct Runtime;
struct Document;
struct Element;

namespace scroll_detail {
// Provisional opt-in for mounted scroll containers. One active destination per runtime.
// Retarget from the displayed offset; stop slices are consumed only at entry.
void smooth_to(Runtime& rt, Element* el, V2 proposed, Slice<const f32> x = {}, Slice<const f32> y = {});
const Element* motion_target(const Document* doc, u64* end);
bool motion_shows(const Document* doc, const Element* el);
void tick_motion(Document* doc, u64 now, bool instant);
// Starts the fling a touch pan's release asked for (EventState::fling) in rt, unless rt prefers
// reduced motion: then the content stops where the finger left it (a snapped container's goes to
// the stop the fling aimed at, scroll_snap). A request without velocity settles a snapped
// container on its nearest stop.
void start_fling(Runtime& rt);
// Ends el's smooth scroll or fling where it is (no Scroll event). For direct offset writers that
// jump, as scroll_to does; anchoring writes leave the motion running.
void stop_motion(Document* doc, Element* el);
}  // namespace scroll_detail
}  // namespace iw::ui
