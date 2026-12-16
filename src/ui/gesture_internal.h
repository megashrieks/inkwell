#pragma once
#include "base/math.h"

namespace iw::ui {
struct Document;
struct Element;
struct Event;
template<typename T> struct Ref;
namespace detail { struct DragState; struct DragSample; }
namespace gesture_detail {
// The velocity (px per second) over the samples of the last 100 ms before the newest of a ring
// (count pushed so far, cap slots): use_drag's release velocity and a touch pan's.
V2 ring_velocity(const detail::DragSample* ring, u32 count, u32 cap);
bool press_frame(const Element* el, const Document* doc, Rect& box, bool& transformed, V2& local_x, V2& local_y);
Document* target_document(const Element* target);
u32 eligible_press(const Document* doc, const Event& down);
bool delivering_press(const Document* doc, u32 id);
// Whether the press id (of any pointer) is still under way.
bool press_live(const Document* doc, u32 id);
// Whether a drag claimed the press id (claim_press): the other drags it armed lost it.
bool press_claimed(const Document* doc, u32 id);
// Reserve this primary press before capture or callbacks can reenter dispatch.
bool claim_press(Document* doc, u32 id, Ref<detail::DragState> owner);
void set_capture(Document* doc, Element* el, u32 press);
void retire_owner(Ref<detail::DragState> owner, u32 id, const Event* release);
}
}
