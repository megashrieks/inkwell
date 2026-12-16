#include "ui/gesture.h"
#include "ui/gesture_internal.h"

#include "ui/events.h"

namespace iw::ui {

namespace gesture_detail {

using detail::DragState;
using detail::DragPhase;

constexpr u64 kVelocityWindowNs = 100'000'000;  // velocity over the last 100 ms of the drag

V2 on_axes(V2 v, DragAxis axis) {
  if (axis == DragAxis::X) v.y = 0;
  else if (axis == DragAxis::Y) v.x = 0;
  return v;
}

void push_sample(DragState& s, V2 pos, u64 time) {
  s.samples[s.sample_count % DragState::kSamples] = {pos, time};
  s.sample_count++;
}

// Over the samples of the last 100 ms before the newest one: a pointer that rested before the
// release (whose release is the only recent sample) has none.
V2 ring_velocity(const detail::DragSample* ring, u32 count, u32 cap) {
  if (count < 2) return {};
  u32 n = min(count, cap);
  const detail::DragSample& newest = ring[(count - 1) % cap];
  const detail::DragSample* oldest = &newest;
  for (u32 i = 2; i <= n; i++) {
    const detail::DragSample& p = ring[(count - i) % cap];
    if (p.time > newest.time || newest.time - p.time > kVelocityWindowNs) break;
    oldest = &p;
  }
  u64 dt = newest.time - oldest->time;
  if (dt < 1'000'000) return {};  // under 1 ms: no meaningful rate
  f32 k = (f32)(1e9 / (f64)dt);
  return {(newest.pos.x - oldest->pos.x) * k, (newest.pos.y - oldest->pos.y) * k};
}

V2 drag_velocity(const DragState& s) { return ring_velocity(s.samples, s.sample_count, DragState::kSamples); }

DragInfo drag_info(const DragState& s, V2 pos) {
  DragInfo d;
  d.start = s.start;
  d.pos = pos;
  d.offset = on_axes({pos.x - s.start.x, pos.y - s.start.y}, s.opts.axis);
  d.delta = on_axes({pos.x - s.last.x, pos.y - s.last.y}, s.opts.axis);
  d.velocity = drag_velocity(s);
  d.box = s.box;
  d.press_time = s.press_time;
  d.time = s.samples[(s.sample_count - 1) % DragState::kSamples].time;
  d.el = s.el;
  d.pointer = s.pointer;
  return d;
}

void drag_end(Ref<DragState> ref, bool cancelled) {
  DragState& s = ref.get();
  if (s.listener) remove_document_listener(s.doc, s.listener);
  s.listener = 0;
  s.phase = DragPhase::Idle;
  // During start the latest input can be ahead of the last delivered move (the delta baseline).
  V2 pos = s.samples[(s.sample_count - 1) % DragState::kSamples].pos;
  DragInfo d = drag_info(s, pos);
  d.cancelled = cancelled;
  if (cancelled) d.velocity = {};
  s.last = pos;
  bool started = s.started;
  s.started = false;
  s.el = nullptr;
  EventRoute live(s.doc, nullptr, {&d.el, 1});
  // Finish the old gesture before notifying the host: that render can remove
  // the handle or its owner. An end callback may itself start another gesture.
  if (started)
    if (auto end = s.opts.on_end) end(d);
  if (auto* current = ref.ptr(); current && current->phase == DragPhase::Idle) current->dragging.set(false);
}

void cancel_disabled(Ref<DragState> ref) {
  DragState* s = ref.ptr();
  if (!s) return;
  if (s->phase == DragPhase::Armed) {
    s->phase = DragPhase::Idle;
    s->el = nullptr;
  } else if (s->phase == DragPhase::Starting || s->phase == DragPhase::Dragging) {
    drag_end(ref, true);
  }
}

DragState* live_drag(Ref<DragState> ref, u32 listener, Element* bound) {
  auto* s = ref.ptr();
  if (!s || s->listener != listener) return nullptr;
  if (bound) return s;
  s->el = nullptr;
  drag_end(ref, true);
  return nullptr;
}

void deliver_move(Ref<DragState> ref, DragState& s, V2 pos) {
  DragInfo d = drag_info(s, pos);
  s.last = pos;
  if (auto move = s.opts.on_move) {
    u32 listener = s.listener;
    EventRoute live(s.doc, nullptr, {&d.el, 1});
    move(d);
    if (!d.el) live_drag(ref, listener, nullptr);
  }
}

void drag_begin(Ref<DragState> ref) {
  DragState& s = ref.get();
  if (!claim_press(s.doc, s.press_id, ref)) {
    s.phase = DragPhase::Idle;
    return;
  }
  s.phase = DragPhase::Starting;
  DragInfo first = drag_info(s, s.start);
  EventRoute live(s.doc, nullptr, {&first.el, 1});
  s.listener = add_document_listener(
      s.doc, EventType::KeyDown,
      [ref](Event& e) {
        DragState* s = ref.ptr();
        if (!s || e.key != platform::Key::Escape ||
            (s->phase != DragPhase::Starting && s->phase != DragPhase::Dragging)) return;
        if (s->opts.disabled) {
          cancel_disabled(ref);
          return;
        }
        e.stop_propagation();
        e.prevent_default();
        drag_end(ref, true);
      },
      true);
  u32 listener = s.listener;
  set_capture(s.doc, first.el, s.press_id);
  auto* current = live_drag(ref, listener, first.el);
  if (!current) return;
  current->dragging.set(true);
  current = live_drag(ref, listener, first.el);
  if (!current) return;
  if (current->opts.disabled) {
    drag_end(ref, true);
    return;
  }
  current->started = true;
  if (auto start = current->opts.on_start) {
    start(first);
    current = live_drag(ref, listener, first.el);
    if (!current) return;
  }
  if (current->opts.disabled) {
    drag_end(ref, true);
    return;
  }
  current->phase = DragPhase::Dragging;
  if (current->sample_count > 1)
    deliver_move(ref, *current, current->samples[(current->sample_count - 1) % DragState::kSamples].pos);
}

void pointer_down(Ref<DragState> ref, Event& e) {
  DragState* s = ref.ptr();
  if (!s || s->opts.disabled || e.button != platform::MouseButton::Left) return;
  u32 id = eligible_press(s->doc, e);
  if (!id) return;
  if (s->phase == DragPhase::Armed && s->press_id != id) {
    // Another contact's press holds it, unless an inner drag claimed that press.
    if (press_live(s->doc, s->press_id) && !press_claimed(s->doc, s->press_id)) return;
    s->phase = DragPhase::Idle;
  }
  if (s->phase != DragPhase::Idle) return;
  if (auto accept = s->opts.accept) {
    if (!accept(e)) return;
    s = ref.ptr();
    if (!s || s->phase != DragPhase::Idle || s->opts.disabled || !e.current || eligible_press(s->doc, e) != id) return;
  }
  if (!press_frame(e.current, s->doc, s->box, s->transformed, s->local_x, s->local_y)) return;
  s->el = e.current;
  s->start = s->last = e.pos;
  s->sample_count = 0;
  s->press_time = e.time;
  s->press_id = id;
  s->pointer = e.pointer;
  push_sample(*s, e.pos, e.time);
  s->phase = DragPhase::Armed;
  if (s->opts.threshold <= 0) drag_begin(ref);
}

void pointer_move(Ref<DragState> ref, Event& e) {
  DragState* s = ref.ptr();
  if (!s || s->phase == DragPhase::Idle || e.current != s->el) return;
  if (!delivering_press(s->doc, s->press_id)) return;
  if (s->opts.disabled) {
    cancel_disabled(ref);
    return;
  }
  s->pointer = e.pointer;
  push_sample(*s, e.pos, e.time);
  if (s->phase == DragPhase::Starting) return;  // drag_begin delivers the latest sample after start
  if (s->phase == DragPhase::Armed) {
    V2 offset = e.pos - s->start;
    if (s->transformed) offset = {dot(s->local_x, offset), dot(s->local_y, offset)};
    f32 dx = fabsf(offset.x), dy = fabsf(offset.y);
    DragAxis axis = s->opts.axis;
    f32 along = axis == DragAxis::X ? dx : axis == DragAxis::Y ? dy : sqrtf(dx * dx + dy * dy);
    f32 across = axis == DragAxis::X ? dy : axis == DragAxis::Y ? dx : 0;
    if (along < s->opts.threshold && across < s->opts.threshold) return;
    // Mostly across a single axis drag when it would start: not this gesture's press.
    if (across > along) {
      s->phase = DragPhase::Idle;
      return;
    }
    drag_begin(ref);
    return;
  }
  if (e.pos.x == s->last.x && e.pos.y == s->last.y) return;
  deliver_move(ref, *s, e.pos);
}

void retire_owner(Ref<DragState> ref, u32 id, const Event* release) {
  auto* s = ref.ptr();
  if (!s || s->press_id != id || (s->phase != DragPhase::Dragging && s->phase != DragPhase::Starting)) return;
  if (s->opts.disabled) {
    drag_end(ref, true);
    return;
  }
  if (release) {
    s->pointer = release->pointer;
    push_sample(*s, release->pos, release->time);
  }
  drag_end(ref, !release);
}


}  // namespace gesture_detail

detail::DragState::~DragState() {
  if (listener && doc) remove_document_listener(doc, listener);
}

Node* Drag::bind(Node* n) const {
  namespace g = gesture_detail;
  Ref<detail::DragState> r = state;
  return n->on(EventType::PointerDown, [r](Event& e) { g::pointer_down(r, e); })
      ->on(EventType::PointerMove, [r](Event& e) { g::pointer_move(r, e); });
}

Drag use_drag(const DragOptions& o, Site site) {
  HookScope scope(site);
  StateHandle<bool> dragging = use_state(false);
  Ref<detail::DragState> ref = use_ref(detail::DragState());
  detail::DragState& s = ref.get();
  s.doc = document();
  s.opts = o;
  s.dragging = dragging;
  use_layout_effect(
      [ref] {
        if (auto* st = ref.ptr(); st && st->opts.disabled) gesture_detail::cancel_disabled(ref);
      },
      o.disabled);
  return Drag{ref, !o.disabled && (s.phase == detail::DragPhase::Starting || s.phase == detail::DragPhase::Dragging) &&
                       dragging.get()};
}

f32 fling_distance(f32 velocity, f32 rate) { return velocity / 1000.f * rate / (1.f - rate); }

u32 snap_index(f32 value, const f32* points, u32 n) {
  u32 best = 0;
  for (u32 i = 1; i < n; i++)
    if (fabsf(points[i] - value) < fabsf(points[best] - value)) best = i;
  return best;
}

f32 rubber_band(f32 value, f32 lo, f32 hi, f32 dimension, f32 c) {
  if (dimension <= 0) return clamp(value, lo, hi);
  auto band = [&](f32 over) { return (1.f - 1.f / (over * c / dimension + 1.f)) * dimension; };
  if (value < lo) return lo - band(lo - value);
  if (value > hi) return hi + band(value - hi);
  return value;
}

f64 glide_ms(f32 distance, f32 velocity, f64 min_ms, f64 max_ms, f32 slope) {
  f32 v = fabsf(velocity), d = fabsf(distance);
  if (v < 1 || d < 0.5f) return min_ms;
  return clamp((f64)slope * d / v * 1000.0, min_ms, max_ms);
}

}  // namespace iw::ui
