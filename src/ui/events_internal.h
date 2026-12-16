#pragma once
// The per document input state of ui/events.cpp, shared with white-box tests that inspect it.
#include "ui/events.h"
#include "ui/gesture.h"
#include "ui/gesture_internal.h"
#include "ui/input_dispatch_internal.h"
#include "ui/tree.h"

namespace iw::ui {

struct Runtime;

namespace events_detail {
enum class PressStep : u8 { None, Begin, Move, Deliver, End, Transfer };

struct PointerCapture {
  Element* target = nullptr;
  u32 press = 0;  // 0 for implicit or explicitly transferred capture

  bool owned_by(u32 id) const { return id && press == id; }
  void retire(u32 id, bool keep_target = false) {
    if (!owned_by(id)) return;
    press = 0;
    if (!keep_target) target = nullptr;
  }
};

// The primary button's press of a pointer: what drags claim and what clicks on release.
struct PrimaryPress {
  u32 live = 0, delivery = 0;
  u32 click = 0;  // native press still eligible to click on release
  Ref<detail::DragState> owner;

  // id: the press's (next_press), the same one its Event::press carries.
  void begin(bool native, PointerCapture& capture, u32 id) {
    capture.retire(live);
    auto old = owner;
    u32 replaced = live;
    owner = {};
    live = id;
    click = native ? id : 0;
    if (old.index) gesture_detail::retire_owner(old, replaced, nullptr);
  }
  void end(PointerCapture& capture, const Event* release, bool keep_capture = false) {
    capture.retire(live, keep_capture);
    auto old = owner;
    u32 id = live;
    owner = {};
    live = 0;
    if (old.index) gesture_detail::retire_owner(old, id, release);
  }
  bool take_click(u32 id) {
    bool allowed = id && click == id;
    click = 0;
    return allowed;
  }
};

// A touch contact pans a scroll container once it moved kPanSlop px and nothing claimed its press.
enum class Pan : u8 { Off, Pending, On };
constexpr f32 kPanSlop = 8;
// The contact positions a pan's release velocity comes from (the last 100 ms of them).
constexpr u32 kPanSamples = 8;
// Touch flings (EventState::Motion). A release slower than kFlingMinSpeed (window px per second)
// just stops, a faster one counts as kFlingMaxSpeed at most, and a contact that rested for
// kFlingRestingNs before lifting flings nothing. The glide slows down exponentially with time
// constant kFlingDecayNs and ends below kFlingRestSpeed: a 2000 px/s release travels about 640 px
// and rests 1.5 s later.
constexpr f32 kFlingMinSpeed = 100;
constexpr f32 kFlingMaxSpeed = 8000;
constexpr f32 kFlingRestSpeed = 20;
constexpr u64 kFlingRestingNs = 50'000'000;
constexpr f64 kFlingDecayNs = 325'000'000;
// Scroll snapping (scroll_snap): a touchpad's scrolling of a snapped container settles on a stop
// once its deltas paused this long.
constexpr f64 kSnapSettleMs = 120;

// A scroll container's stops (scroll_snap), copied: x's first, then y's.
struct SnapStops {
  Array<f32> stops;
  u32 nx = 0;
  Slice<const f32> x() const { return {stops.data, nx}; }
  Slice<const f32> y() const { return {stops.data + nx, stops.len - nx}; }
};

// The press of one pointer: the primary pointer's (EventState itself: the mouse, or the touch
// contact or pen that pressed while it was idle, drives hover, active, focus and clicks), or
// another touch contact's or pen's (TouchSlot: its own capture, drags and activation, nothing else).
struct PointerTrack {
  platform::PointerInfo info;  // the pointer, as of its latest event
  PointerCapture capture;      // pointer moves and releases go to its target
  PrimaryPress primary;
  u8 buttons = 0;              // pressed buttons, bit per MouseButton
  // The activation of the track's latest press (press_active): each pointer has its own, so a
  // second finger's press neither ends nor is ended by the first finger's.
  u32 press_serial = 0;        // the latest press (Event::press, any button), never 0 once there was one
  u32 press_live = 0;          // press_serial while its activation holds, else 0
  platform::MouseButton live_button = platform::MouseButton::None;  // its button
  Element* live_target = nullptr;  // its target: disabling it or making it inert ends the activation
  Pan pan = Pan::Off;
  u8 pan_axes = 0;             // On: touch-action mask of elements up to pan_el (bit 0 x, bit 1 y)
  u8 pan_self = 0;             // On: pan_el's scrollable axes with scroll range at lock (bit 0 x, bit 1 y)
  u8 pan_chained = 0;          // On: pan_el's axes whose overflow scrolled an ancestor (bit 0 x, bit 1 y)
  V2 pan_from;                 // Pending: the press position; On: the contact's last position
  V2 pan_x = {1, 0}, pan_y = {0, 1};  // On: a window movement in pan_el's axes (rows of its inverse transform)
  Element* pan_el = nullptr;   // Pending: the pressed element; On: the scroll container panned
  Element* stopped_snap = nullptr;  // snapped container whose fling this press stopped; settles on release if not panned
  // The contact's distinct positions since the press, a ring (the release velocity).
  detail::DragSample pan_samples[kPanSamples];
  u32 pan_sample_count = 0;
};

struct TouchSlot : PointerTrack {
  V2 pos;          // the contact's last position, window logical px
  u32 serial = 0;  // the id of the press that took the slot: handlers can free and reuse it
};
constexpr u32 kTouchSlots = 10;
}  // namespace events_detail

struct EventState : events_detail::PointerTrack {
  struct Edit {
    input_detail::Origin origin;
    u32 codepoint;
    u32 next;
    bool ready = false, prevented = false;
  };
  Edit edits[4];
  Array<Edit> overflow;
  static constexpr u32 none = ~0u;
  u32 head = none, tail = none, free = none, slots = 0;
  Edit& edit(u32 i) {
#ifdef IW_TEST_EDIT_PROBE
    IW_TEST_EDIT_PROBE();
#endif
    return i < 4 ? edits[i] : overflow[i - 4];
  }
  u32 reserve_edit(input_detail::Origin origin, u32 cp) {
    u32 i = free;
    if (i != none) free = edit(i).next;
    else {
      i = slots++;
      if (i >= 4) overflow.emplace();
    }
    edit(i) = {origin, cp, none};
    if (tail == none) head = i;
    else edit(tail).next = i;
    return tail = i;
  }
  void pop_edit() {
    u32 i = head;
    auto& e = edit(i);
    head = e.next;
    if (head == none) tail = none;
    e.next = free;
    free = i;
  }
  input_detail::Dispatch* input = nullptr;
  u64 ime_generation = 1;
  V2 pointer;                // last pointer position, window logical px
  u64 time = 0;              // time of the input being handled (Event::time)
  bool inside = false;       // the pointer is over the window
  bool window_focused = true;
  Element* under = nullptr;  // topmost element under the pointer, text nodes included (the cursor)
  Element* press = nullptr;    // target of the last press (click synthesis)
  platform::MouseButton press_button = platform::MouseButton::None;
  u8 press_clicks = 0;
  bool clicking = false;        // the press's Click or DoubleClick is being dispatched
  bool track_press = false;     // swallow the matching release, without a thumb grab
  bool marker_press = false;    // the primary press jumped to a scrollbar marker: its release does nothing
  Element* drag = nullptr;     // scroll container whose scrollbar is dragged
  // The scroll container moving by itself: a smooth scroll to `to`, or a touch fling (velocity
  // nonzero: the content's velocity in window px per second at start, slowing down exponentially;
  // `to`: the glide covered so far in el's axes); fx, fy: el's axes (rows of its inverse
  // transform); axes: what the touch-action of the elements up to el allows (bit 0 x, bit 1 y);
  // chain: el's axes (bit 0 x, bit 1 y) along which the pan chained into an ancestor, so their
  // unconsumed glide continues up the chain. snapped (bit 0 x, bit 1 y): along that axis the fling
  // glides exactly `glide` px (to a stop of el's, scroll_snap) in the same time, its distance
  // stretched or shortened.
  struct Motion {
    Element* el = nullptr;
    Runtime* owner = nullptr;
    V2 from, to;
    u64 start = 0;
    V2 velocity;
    V2 fx = {1, 0}, fy = {0, 1};
    u8 axes = 0;
    u8 chain = 0;
    u8 snapped = 0;
    V2 glide;
  } motion;
  // A pan's release asks for a fling (owner null): the runtime that delivered the release starts
  // it (scroll_detail::start_fling). With no velocity: a snapped container's pan ended without a
  // fling, it settles on its nearest stop.
  Motion fling;
  // Snapped ancestors scrolled by blocked chained axes of the active fling, settled when the fling
  // ends, hands over, or is interrupted.
  Array<Element*> chained_snaps;
  // scroll_snap's stops, by scroll container (empty: no container snaps, input pays one test).
  HashMap<const Element*, events_detail::SnapStops> snaps;
  // The snapped container a touchpad scrolled, settling settle_timer after its last delta.
  Element* settle = nullptr;
  TimerId settle_timer;
  u32 drag_axis = 0;
  f32 drag_grab = 0;           // pointer offset from the thumb start
  Element* bar = nullptr;      // scroll container whose scrollbar is under the pointer
  Element* space = nullptr;    // button pressed with Space (clicks on release)
  bool keyboard = false;       // the last input was a key (else a pointer press)
  Element* within = nullptr;   // the element whose ancestor chain carries StateFocusWithin
  Element* nav_start = nullptr;  // where Tab starts when nothing has focus (the element that lost it,
                                 // a pressed element that could not take it)
  Array<Element*> entered;     // hovered elements that got PointerEnter: they get PointerLeave
  u64 hit_scrolls = 0;         // events_detail::g_scrolls at the last hit test of the resting pointer
  // add_document_listener, in registration order.
  struct Listener {
    u32 id;
    EventType type;
    bool capture;
    Fn<void(Event&)> fn;
  };
  Array<Listener> listeners;
  u32 next_listener = 1;
  u32 press_ids = 0;   // the last press id given (events_detail::next_press)
  u32 delivering = 0;  // the press whose event dispatch_press is delivering (innermost; 0: none)
  // The innermost pointer event dispatch_press is delivering is another pointer's than the primary
  // one's (a second finger's): consume_press leaves the primary pointer's click alone.
  bool delivering_other = false;
  // Touch contacts and pens pressed while the primary pointer was busy (free: info.id 0).
  events_detail::TouchSlot contacts[events_detail::kTouchSlots];
  u32 slot_count = 0;  // slots in use
};

}  // namespace iw::ui
