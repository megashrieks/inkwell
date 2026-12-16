#pragma once
#include "ui/cascade.h"
#include "ui/components/roving_focus.h"
#include "ui/gesture.h"
#include "ui/overlay.h"
#include "ui/paint.h"

namespace iw::ui::components {

// A scalar numeric control. Set value to control it, or default_value for local state.
// Slider({.value = gain.get(), .label = "Gain", .on_value_change = [gain](f32 v) { gain.set(v); }});
// Invalid limits, steps and grids not provably distinguishable in f32 disable input without snapping the display.
// Debug builds report a precision rejection once for the mounted control's unchanged grid.
struct SliderProps {
  static constexpr bool memo_equal_keeps_references = true;
  f32 min = 0, max = 100, step = 1;
  overlay::Controlled<f32> value;
  f32 default_value = 0;
  Str label;
  bool disabled = false;
  Orientation orientation = Orientation::Horizontal;
  Fn<void(f32)> on_value_change;
  bool operator==(const SliderProps& o) const {
    return min == o.min && max == o.max && step == o.step && value == o.value && default_value == o.default_value &&
           detail::same_view(label, o.label) && disabled == o.disabled && orientation == o.orientation &&
           detail::callbacks_equal(on_value_change, o.on_value_change);
  }
};

namespace detail {

struct SliderScale {
  f32 min, max, step;
  f32 grid(f64 index) const { return (f32)(min + index * step); }
  bool positive_grid() const {
    return __builtin_isfinite(min) && __builtin_isfinite(max) && max > min && __builtin_isfinite(step) && step > 0;
  }
  static f32 inward_spacing(f32 peak) { return peak - __builtin_nextafterf(peak, 0.f); }
  bool valid(u64* whole = nullptr) const {
    if (!positive_grid()) return false;
    f64 span = ((f64)max - min) / step;
    if (span >= 0x1p52) return false;  // leave room for an exact adjacent index
    f64 nearest = __builtin_round(span);
    f64 last = grid(nearest) == max ? nearest : __builtin_floor(span);
    if (last > 0 && (!(grid(1) > min) || !(grid(last) > grid(last - 1)) || grid(last) > max)) return false;
    if (last > 0) {
      // The widest inward f32 spacing bounds rounding everywhere on the grid.
      f32 peak = iw::max(__builtin_fabsf(min), __builtin_fabsf(grid(last)));
      f32 spacing = inward_spacing(peak);
      if (step < spacing) return false;
      if (step == spacing) {
        // A half-spacing phase can round consecutive indices to the same even float.
        // Include phases that become a tie in the grid's f64 addition at the far end.
        f64 phase = __builtin_fabs(__builtin_remainder((f64)min, (f64)step));
        if ((f64)peak + phase == (f64)peak + .5 * step) return false;
      }
    }
    if (whole) *whole = (u64)last;
    return true;
  }
  void disable_grid() {
    if (!__builtin_isfinite(min)) min = 0;
    if (!__builtin_isfinite(max) || max < min) max = min;
    step = 0;
  }
  f64 percent(f32 v) const { return max > min ? 100 * ((f64)v - min) / ((f64)max - min) : 0; }
  f32 snap(f64 v) const {
    if (!(v > min)) return min;
    if (v >= max) return max;
    if (!(step > 0) || !__builtin_isfinite(step)) return (f32)v;
    return (f32)iw::min((f64)max, min + __builtin_round((v - min) / step) * step);
  }
  bool key(platform::Key k, f32 now, f32& out) const {
    using platform::Key;
    f64 n = __builtin_round(((f64)now - min) / step);
    // max is reachable even when it lies between steps. Move back from the next grid index.
    if (now == max && (f32)(min + n * step) != max) n = __builtin_ceil(((f64)max - min) / step);
    switch (k) {
      case Key::Home: out = min; return true;
      case Key::End: out = max; return true;
      case Key::Left: case Key::Down: --n; break;
      case Key::Right: case Key::Up: ++n; break;
      case Key::PageDown: n -= 10; break;
      case Key::PageUp: n += 10; break;
      default: return false;
    }
    out = snap(min + n * step);
    return true;
  }
};

struct SliderAxisPoint { f64 px = 0, size = 0; };

template<u32 N> struct SliderGesture {
  static constexpr u32 thumbs = N;
  SliderScale scale{};
  f32 before = 0, last = 0;
  SliderAxisPoint press, sampled;
  f64 grip_offset = 0;
  f32 origin = 0;
  bool grabbed = false, pending = false;
  Document* doc = nullptr;
  Ref<Element*> rail, handle[N];
  StateHandle<bool> dragging;
  u32 active = 0;
  bool disabled = false, vertical = false;
#if IW_DEBUG
  SliderScale reported{};
#endif
  bool valid_grid(const SliderScale& candidate, u64* whole = nullptr) {
    bool ok = candidate.valid(whole);
#if IW_DEBUG
    if (ok || !candidate.positive_grid()) reported = {};
    else if (reported.min != candidate.min || reported.max != candidate.max || reported.step != candidate.step) {
      reported = candidate;
      f32 peak = iw::max(__builtin_fabsf(candidate.min), __builtin_fabsf(candidate.max));
      log_info("%s: step %.9g is not representable between %.9g and %.9g (float spacing %.9g)",
               N == 1 ? "Slider" : "RangeSlider", (f64)candidate.step, (f64)candidate.min, (f64)candidate.max,
               (f64)SliderScale::inward_spacing(peak));
    }
#endif
    return ok;
  }
};

struct SliderInput : SliderGesture<1> {
  overlay::ControllableSetter<f32> set;
  f32 current(u32) const { return scale.snap(set.current()); }
  f32 limit(u32, f32 v) const { return scale.snap(v); }
  void change(u32, f32 v) const {
    // A synchronous update may replace this slot or unmount the component.
    auto callback = set.slot.get().on_change;
    if (!set.slot.get().prop.set) set.own.set(v);
    if (callback) callback(v);
  }
};

inline bool slider_rtl(const Element* el) {
  return el && el->style_scope && el->style_scope->rtl;
}

template<typename S> void slider_propose(S& s, f32 to) {
  to = s.limit(s.active, to);
  if (to == s.last) return;
  s.last = to;
  s.pending = true;
  s.change(s.active, to);
}

template<typename S> bool slider_position(const S& s, V2 pos, SliderAxisPoint& point) {
  Element* rail = s.rail.get();
  if (!rail) return false;
  // Sample the painted rail, including ancestor transforms and scroll, on input only.
  V2 local;
  f32 size = s.vertical ? rail->rect.h() : rail->rect.w();
  if (!(size > 0) || !element_local_point(rail, s.doc, pos, &local)) return false;
  point = {s.vertical ? local.y : local.x, size};
  if (s.vertical || slider_rtl(rail)) point.px = point.size - point.px;
  return true;
}

template<typename S> bool slider_painted_center(const S& s, SliderAxisPoint& center) {
  Element* thumb = s.handle[s.active].get();
  if (!thumb) return false;
  Rect b = element_box(thumb, s.doc).border;
  return slider_position(s, {(b.x0 + b.x1) * .5f, (b.y0 + b.y1) * .5f}, center);
}

template<typename S> bool slider_anchor_grip(S& s, V2 pos) {
  SliderAxisPoint center;
  if (!slider_position(s, pos, s.press) || !slider_painted_center(s, center)) return false;
  s.grip_offset = s.press.px - center.px;
  s.sampled = s.press;
  s.origin = s.before;
  return true;
}

template<typename S> bool slider_displacement(S& s, V2 pos, SliderAxisPoint& point, f64& pixels) {
  if (s.disabled || !slider_position(s, pos, point)) return false;
  // Rendering a new controlled value is not pointer motion. A changed rail
  // size still needs a sample, even at the same local pixel.
  if (point.px == s.sampled.px && point.size == s.sampled.size) return false;
  if (s.grabbed && point.size != s.press.size) {
    // Measure the resized painted thumb, not a scaled numeric percentage. Its
    // current value may already include accepted moves; never count them twice.
    SliderAxisPoint center;
    if (!slider_painted_center(s, center)) return false;
    s.press = {center.px + s.grip_offset, center.size};
    s.origin = s.current(s.active);
  }
  pixels = s.grabbed ? point.px - s.press.px : point.px;
  return true;
}

template<typename S> void slider_point(S& s, V2 pos) {
  SliderAxisPoint point;
  f64 pixels;
  if (!slider_displacement(s, pos, point, pixels)) return;
  f64 span = (f64)s.scale.max - s.scale.min;
  f64 anchor = s.grabbed ? ((f64)s.origin - s.scale.min) / span : 0;
  f64 delta = pixels / point.size;
  f64 fraction = anchor + delta;
  f32 value = s.grabbed && delta == 0 ? s.origin : fraction <= 0 ? s.scale.min : fraction >= 1 ? s.scale.max :
              s.scale.snap((s.grabbed ? s.origin : s.scale.min) + delta * span);
  s.sampled = point;
  slider_propose(s, value);
}

template<typename S> bool slider_focus_thumb(Ref<S> h) {
  S& s = h.get();
  Element* target = s.handle[s.active].get();
  if (!target) return false;
  EventRoute live(s.doc, nullptr, {&target, 1});
  u32 sequence = s.sequence;
  focus(s.doc, target, false);
  S* current = h.ptr();
  return live.doc && target && current && !current->disabled && current->sequence == sequence &&
         current->handle[current->active].get() == target && live.doc->focus == target;
}

template<typename S> void slider_sample(Ref<S> h, const DragInfo& d) {
  if constexpr (S::thumbs == 2) {
    S& s = h.get();
    if (!s.accepted) return;
    if (s.choose_on_move) {
      SliderAxisPoint point;
      f64 pixels;
      if (!slider_displacement(s, d.pos, point, pixels)) return;
      if (pixels != 0) {
        s.active = pixels > 0;
        s.choose_on_move = false;
        s.accepted = false;
        if (!slider_focus_thumb(h)) return;
        h.get().accepted = true;
      }
    }
  }
  slider_point(h.get(), d.pos);
}

inline bool slider_thumb_hit(Element* thumb, Document* doc, V2 pos) {
  V2 local;
  return element_local_point(thumb, doc, pos, &local) && Rect{0, 0, thumb->rect.w(), thumb->rect.h()}.contains(local);
}

template<typename S> bool slider_choose_thumb(S& s, V2 pos) {
  bool hits[2]{};
  for (u32 i = 0; i < 2; ++i) hits[i] = slider_thumb_hit(s.handle[i].get(), s.doc, pos);
  s.choose_on_move = false;
  if (hits[0] != hits[1]) {
    s.active = hits[1];
  } else {
    SliderAxisPoint pointer, centers[2];
    if (!slider_position(s, pos, pointer)) return false;
    for (u32 i = 0; i < 2; ++i) {
      Element* thumb = s.handle[i].get();
      if (!thumb) return false;
      Rect b = element_box(thumb, s.doc).border;
      if (!slider_position(s, {(b.x0 + b.x1) * .5f, (b.y0 + b.y1) * .5f}, centers[i])) return false;
    }
    f64 da = fabs(pointer.px - centers[0].px), db = fabs(pointer.px - centers[1].px);
    if (da != db) s.active = db < da;
    else if (centers[0].px == centers[1].px && pointer.px != centers[0].px) s.active = pointer.px > centers[0].px;
    else s.active = s.doc->focus == s.handle[1].get();
    s.choose_on_move = hits[0] && centers[0].px == centers[1].px && s.current(0) == s.current(1);
  }
  s.grabbed = hits[s.active];
  return true;
}

template<typename S> Drag slider_drag(Ref<S> h) {
  Drag drag = use_drag({.axis = h.get().vertical ? DragAxis::Y : DragAxis::X, .threshold = 0, .disabled = h.get().disabled,
    .on_start = [h](const DragInfo& d) {
      S& s = h.get();
      if constexpr (S::thumbs == 2) {
        ++s.sequence;
        s.accepted = false;
        if (!slider_choose_thumb(s, d.pos)) return;
      } else s.grabbed = slider_thumb_hit(s.handle[0].get(), s.doc, d.pos);
      s.before = s.last = s.current(s.active);
      s.pending = false;
      s.sampled = {};
      bool grabbed = s.grabbed && slider_anchor_grip(s, d.pos);
      s.grabbed = grabbed;
      if constexpr (S::thumbs == 2) {
        s.choose_on_move &= grabbed;
        if (!slider_focus_thumb(h)) return;
        h.get().accepted = true;
      }
      if (!grabbed) slider_point(h.get(), d.pos);
    },
    .on_move = [h](const DragInfo& d) { slider_sample(h, d); },
    .on_end = [h](const DragInfo& d) {
      if (auto* s = h.ptr(); s && !s->disabled) {
        if constexpr (S::thumbs == 2) {
          ++s->sequence;
          if (!s->accepted) return;
        }
        if (d.cancelled) slider_propose(*s, s->before);
        else slider_sample(h, d);
      }
    }});
  h.get().dragging = drag.state.get().dragging;
  return drag;
}

template<typename S> Node* slider_semantics(Node* n, Ref<S> h, u32 side, Str label, f32 lo, f32 hi) {
  S& input = h.get();
  f32 current = input.current(side);
  // Follow the displayed value unless an unacknowledged pointer proposal still
  // needs to be superseded. Never rebase the press-time Escape target.
  if (side == input.active && (!input.pending || input.last == current)) {
    input.last = current;
    input.pending = false;
  }
  n->role("slider")->aria("label", label)->aria("orientation", h.get().vertical ? Str("vertical") : Str("horizontal"))
    ->aria("valuemin", fmt("%.9g", (f64)lo))->aria("valuemax", fmt("%.9g", (f64)hi))
    ->aria("valuenow", fmt("%.9g", (f64)current))->tab_index(h.get().disabled ? -1 : 0);
  // An input range's step attribute (ui/a11y.h AccessRange::step).
  if (input.scale.step > 0) n->attr("step", fmt("%.9g", (f64)input.scale.step));
  // An assistive technology sets the value: one proposal of the value it asked for (snapped to the
  // step and kept within the limits), not a key press per step against a controlled value that
  // only moves when the owner renders it.
  n->on(EventType::SetRange, [h, side](Event& e) {
    S& s = h.get();
    if (s.disabled) return;
    e.prevent_default();
    if (s.dragging.get()) return;  // the pointer owns value proposals until release or cancellation
    f32 to = s.limit(side, (f32)e.value);
    if (to != s.current(side)) s.change(side, to);
  });
  n->on_key_down([h, side](Event& e) {
    S& s = h.get();
    if (s.disabled) return;
    f32 to;
    auto k = e.key;
    using platform::Key;
    if ((k == Key::Left || k == Key::Right) && !s.vertical && slider_rtl(e.current)) k = k == Key::Left ? Key::Right : Key::Left;
    if (!s.scale.key(k, s.current(side), to)) return;
    e.prevent_default();
    if (s.dragging.get()) return;  // the pointer owns value proposals until release or cancellation
    to = s.limit(side, to);
    if (to != s.current(side)) s.change(side, to);
  });
  if (h.get().disabled) n->disabled()->aria("disabled", "true");
  return n;
}

inline Node* slider_thumb(Ref<Element*> el, bool start, bool vertical = false) {
  constexpr Str low = "absolute left-0 top-1/2 size-4 -translate-x-1/2 -translate-y-1/2 rounded-full border-2 border-primary bg-background focus-visible:ring-1 focus-visible:ring-ring rtl:left-auto rtl:right-0 rtl:translate-x-1/2";
  constexpr Str high = "absolute right-0 top-1/2 size-4 translate-x-1/2 -translate-y-1/2 rounded-full border-2 border-primary bg-background focus-visible:ring-1 focus-visible:ring-ring rtl:right-auto rtl:left-0 rtl:-translate-x-1/2";
  constexpr Str top = "absolute left-1/2 top-0 size-4 -translate-x-1/2 -translate-y-1/2 rounded-full border-2 border-primary bg-background focus-visible:ring-1 focus-visible:ring-ring";
  return div(vertical ? top : start ? low : high)
    ->ref(el)->data("slot", "slider-thumb");
}

template<typename... C> Node* slider_track(Ref<Element*> ref, bool vertical, f64 start, f64 end, C... children) {
  constexpr Str horizontal = "absolute left-(--slider-start) rtl:left-auto rtl:right-(--slider-start) h-full w-(--slider-fill) rounded-full bg-primary";
  constexpr Str upright = "absolute bottom-0 w-full h-(--slider-fill) rounded-full bg-primary";
  Node* fill = div(vertical ? upright : horizontal, children...)
    ->data("slot", "slider-range")->var("--slider-start", fmt("%g%%", start))->var("--slider-fill", fmt("%g%%", end - start));
  return div(vertical ? Str("relative h-full w-1.5 rounded-full bg-muted") : Str("relative h-1.5 w-full rounded-full bg-muted"), fill)->ref(ref)->data("slot", "slider-track");
}

inline Node* slider_surface(Node* rail, bool vertical = false) {
  constexpr Str horizontal = "flex h-8 w-full items-center rounded-none px-2 focus-visible:ring-1 focus-visible:ring-ring disabled:opacity-50";
  constexpr Str upright = "flex h-40 w-8 justify-center rounded-none py-2 focus-visible:ring-1 focus-visible:ring-ring disabled:opacity-50";
  return div(vertical ? upright : horizontal, rail);
}

inline Node* SliderRoot(const SliderProps& p) {
  auto h = use_ref(SliderInput{});
  SliderInput& s = h.get();
  SliderScale scale{p.min, p.max, p.step};
  bool valid = s.valid_grid(scale);
  if (!valid) scale.disable_grid();
  auto v = overlay::use_controllable_state(p.value, scale.snap(p.default_value), p.on_value_change);
  s.scale = scale;
  s.set = v.set;
  s.doc = document();
  s.vertical = p.orientation == Orientation::Vertical;
  s.disabled = p.disabled || !valid;
  s.rail = use_ref((Element*)nullptr);
  s.handle[0] = use_ref((Element*)nullptr);
  Node* rail = slider_track(s.rail, s.vertical, 0, scale.percent(scale.snap(v.value)), slider_thumb(s.handle[0], false, s.vertical));
  Node* root = slider_surface(rail, s.vertical)->data("slot", "slider");
  return slider_drag(h).bind(slider_semantics(root, h, 0, p.label, scale.min, scale.max));
}

}  // namespace detail

inline Node* Slider(const SliderProps& p) { return component(detail::SliderRoot, p); }

}  // namespace iw::ui::components
