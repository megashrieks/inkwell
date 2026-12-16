#pragma once
// Gestures: pointer drags with a start threshold, pointer capture, release velocity, and the
// physics helpers that turn a release into motion (momentum, snapping, rubber banding). The
// foundation of Slider, Resizable, Carousel, Drawer and swipe-to-dismiss toasts.
//
//   // A card dragged sideways that snaps back, or flies off when flung.
//   Node* Card() {
//     StateHandle<f32> x = use_state(0.f);
//     Drag drag = use_drag({.axis = DragAxis::X,
//                               .on_move = [x](const DragInfo& d) { x.set(d.offset.x); },
//                               .on_end = [x](const DragInfo& d) {
//                                 f32 to = d.offset.x + fling_distance(d.velocity.x);
//                                 x.set(d.cancelled || fabsf(to) < 200 ? 0 : to < 0 ? -400 : 400);
//                               }});
//     return drag.bind(div(drag.dragging ? "translate-x-(--x)"
//                                           : "translate-x-(--x) transition-transform duration-500 "
//                                             "ease-[cubic-bezier(0.32,0.72,0,1)]")
//                          ->var("--x", fmt("%gpx", (f64)x.get())));
//   }
//
// Motion after the release is a transition (ui/anim.h) towards where the gesture lands: the
// component computes the target (fling_distance for momentum, snap_index for snap points,
// rubber_band past the ends while dragging) and lets a transition with a decelerating curve take
// the element there (glide_ms matches its duration to the release velocity). So momentum costs no
// frames off screen or while the window is covered, like every animation, and while dragging a
// frame runs only when the pointer moves.
//
// The drag. A primary button press, a touch contact or a pen tip on the bound element (or inside
// it) arms the gesture; it starts once the pointer moved `threshold` local px along the allowed axes
// (0: at the press, a slider's thumb jumps there), captures the pointer to the bound element (moves
// and the release reach it wherever the pointer goes, even when the pressed child unmounts), and
// calls on_start before on_move.
// Moves during capture transfer or on_start coalesce to the latest position. A single axis
// drag whose first movement goes more across than along its axis lets the
// press go (a vertical swipe over a horizontal carousel is not its drag). The release calls on_end
// with the velocity over the last 100 ms (0 when the pointer rested before letting go). Escape, the
// window losing focus during the press, or the bound element unmounting mid-drag (PointerCancel)
// ends it with `cancelled`: put things back. The drag consumes its press (consume_press): the
// release clicks nothing wherever it lands (a dragged link, card or a row's handle does not click).
//
// Ownership uses the bound element's axes at press time. Without an inverse it declines the
// press. For nested drags the first to qualify wins; ties on a bubbling event go to the
// innermost. This does not change callback coordinates: offset and delta still mask window axes.
// An outer drag that lost the press never started, so it sees nothing; the drag that claimed
// takes the pointer's capture, which sends PointerCancel to whatever held it before.
// Each pointer drives its own press (ui/events.h): two fingers on two sliders drag both, and
// DragInfo::pointer tells which pointer, its pressure and tilt. One drag follows one pointer at a
// time: a second finger on an element whose drag is armed or under way does not take it over.
// A touch press no drag claimed within 8 px pans the scroll container around it instead, with
// chaining and a release fling (ui/events.h; touch-none on the bound element keeps the contact
// for the drag).
// Once claimed, release or cancellation ends the drag even if an event listener stops propagation.
// Positions are window logical px (Event::pos), times the runtime clock (Event::time): the testing
// toolkit's fake clock drives velocities in tests (Screen::drag). A drag allocates nothing.
//
// Not thread safe: the UI thread.
#include "ui/tree.h"

namespace iw::ui {

enum class DragAxis : u8 { Both, X, Y };

struct DragInfo {
  V2 start;          // the press position, window logical px
  V2 pos;            // the pointer now
  V2 offset;         // pos - start along the allowed axes (0 on the other)
  V2 delta;          // since the last call
  V2 velocity;       // full window-space velocity in px per second over the last 100 ms
  Rect box;          // the bound element's border box at the press (a slider maps pos through it)
  u64 press_time = 0;  // when the press happened (Event::time, time_ns units)
  u64 time = 0;        // when the latest input happened
  Element* el = nullptr;  // the bound element; cleared if it retires during callback delivery
  bool cancelled = false; // on_end: Escape or PointerCancel (restore what the drag changed)
  // The pointer driving the drag, as of its latest event: the mouse, a touch contact or a pen (its
  // pressure and tilt: a pen drawing a stroke).
  platform::PointerInfo pointer;
};

struct DragOptions {
  DragAxis axis = DragAxis::Both;
  f32 threshold = 3;  // px the pointer moves before the drag starts (presses below it stay clicks)
  bool disabled = false;
  // Whether a press may start the drag (e.target: what was pressed); null: every left press does.
  // Toaster's toasts leave presses on their buttons alone.
  Fn<bool(const Event&)> accept;
  Fn<void(const DragInfo&)> on_start;
  Fn<void(const DragInfo&)> on_move;
  Fn<void(const DragInfo&)> on_end;
};

namespace detail {
enum class DragPhase : u8 { Idle, Armed, Starting, Dragging };
struct DragSample {
  V2 pos;
  u64 time = 0;
};
struct DragState {
  static constexpr u32 kSamples = 8;
  Document* doc = nullptr;
  DragOptions opts;
  StateHandle<bool> dragging;
  DragPhase phase = DragPhase::Idle;
  bool started = false;  // start survived the host's synchronous frame request
  bool transformed = false;

  u32 listener = 0;  // the Escape listener while dragging
  Element* el = nullptr;
  V2 start, last;
  Rect box;
  V2 local_x, local_y;  // rows of the press-time inverse linear map, when transformed
  DragSample samples[kSamples];
  u64 press_time = 0;
  u32 press_id = 0;  // the press (Event::press) it armed on
  platform::PointerInfo pointer;  // the press's pointer, as of its latest event
  u32 sample_count = 0;  // pushed since the press (the ring holds the last kSamples)
  DragState() = default;
  DragState(const DragState& o) = default;
  ~DragState();
};
}  // namespace detail

struct Drag {
  Ref<detail::DragState> state;
  bool dragging = false;  // a drag is under way (render it without transitions)
  // Puts the gesture's handlers on an element node (the drag area) and returns it.
  Node* bind(Node* n) const;
};

// The drag gesture of a component. Options are read at each event (the latest render's).
Drag use_drag(const DragOptions& o, Site site = Site());

// ---- Physics. Velocities in px per second, distances in px.
// Deceleration per ms of a fling that slows down exponentially (UIScrollView's rates).
constexpr f32 kDecelerationNormal = 0.998f;
constexpr f32 kDecelerationFast = 0.99f;
// How far a fling at `velocity` travels until it stops (signed like velocity).
f32 fling_distance(f32 velocity, f32 rate = kDecelerationNormal);
// The index of the point nearest to value (n > 0).
u32 snap_index(f32 value, const f32* points, u32 n);
// A position dragged past [lo, hi] resists: the overshoot shrinks the further it goes, towards
// `dimension` (the size of the dragged view) at most. Inside the range: value.
f32 rubber_band(f32 value, f32 lo, f32 hi, f32 dimension, f32 c = 0.55f);
// The duration (ms, within [min_ms, max_ms]) of a transition over `distance` whose curve starts
// with `slope` (its first control point's y1 / x1) so that it starts at `velocity`: the release
// carries on without a jump in speed. The default slope is cubic-bezier(0.32, 0.72, 0, 1)'s (drawer).
f64 glide_ms(f32 distance, f32 velocity, f64 min_ms = 150, f64 max_ms = 600, f32 slope = 0.72f / 0.32f);

}  // namespace iw::ui
