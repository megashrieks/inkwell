#pragma once
#include "ui/components/slider.h"

namespace iw::ui::components {

// RangeSlider({.value = prices.get(), .max = 5000, .step = 100,
//                  .on_value_change = [prices](RangeSliderValue v) { prices.set(v); }});
// With value set the parent owns both ends: the slider shows them and asks through
// on_value_change. Unset, the slider keeps its own pair, starting at default_value (by default
// the whole track). An impossible gap disables input. Set dir="rtl" on an ancestor to reverse
// the track and horizontal arrows.
struct RangeSliderValue {
  f32 low = -__builtin_inff(), high = __builtin_inff();  // an end left out is the track's end
  bool operator==(const RangeSliderValue&) const = default;
};

struct RangeSliderProps {
  static constexpr bool memo_equal_keeps_references = true;
  overlay::Controlled<RangeSliderValue> value;  // set: controlled, the slider shows it
  f32 min = 0, max = 100, step = 1;
  u32 min_steps_between = 0;
  RangeSliderValue default_value;  // the pair at first, uncontrolled
  Str low_label = "Minimum", high_label = "Maximum";
  bool disabled = false;
  Fn<void(RangeSliderValue)> on_value_change;
  bool operator==(const RangeSliderProps& o) const {
    return value == o.value && min == o.min && max == o.max && step == o.step &&
           min_steps_between == o.min_steps_between && default_value == o.default_value &&
           detail::same_view(low_label, o.low_label) &&
           detail::same_view(high_label, o.high_label) &&
           disabled == o.disabled && detail::callbacks_equal(on_value_change, o.on_value_change);
  }
};

namespace detail {

struct RangeSliderInput : SliderGesture<2> {
  overlay::ControllableSetter<RangeSliderValue> set;
  bool choose_on_move = false, accepted = false;
  u32 sequence = 0;  // a nested cancel/start/end invalidates a suspended focus callback
  u32 steps = 0;

  u64 whole = 0;
  f32 grid(u64 i) const { return scale.grid((f64)i); }
  u64 index(f32 v) const { return (u64)__builtin_round(((f64)v - scale.min) / scale.step); }
  bool fits(f32 low, f32 high) const {
    u64 from = index(low);
    return low < high && from <= whole - steps && grid(from + steps) <= high;
  }
  f32 low_ceiling(f32 high) const {
    if (!steps) return high;
    u64 lo = 0, hi = iw::min(index(high), whole);
    u64 guess = hi > steps ? hi - steps : 0;
    f32 v = grid(guess);
    if (fits(v, high)) {
      if (guess == hi || !fits(grid(guess + 1), high)) return v;
      lo = guess;
    } else hi = guess;
    while (lo < hi) {
      u64 mid = lo + (hi - lo + 1) / 2;
      if (fits(grid(mid), high)) lo = mid; else hi = mid - 1;
    }
    return grid(lo);
  }
  f32 high_floor(f32 low) const {
    if (!steps) return low;
    u64 lo = index(low) + steps, hi = whole;
    if (grid(lo) > low) return grid(lo);
    // Adjacent grid indices can round to the same f32. Choose the first larger
    // representable grid endpoint, never an off-grid float between endpoints.
    while (lo < hi) {
      u64 mid = lo + (hi - lo) / 2;
      if (grid(mid) > low) hi = mid; else lo = mid + 1;
    }
    return grid(lo) > low ? grid(lo) : scale.max;
  }
  RangeSliderValue pair() const {
    RangeSliderValue v = set.current();
    v.low = iw::min(scale.snap(v.low), low_ceiling(scale.max));
    v.high = iw::max(scale.snap(v.high), high_floor(v.low));
    return v;
  }
  f32 current(u32 side) const { RangeSliderValue v = pair(); return side ? v.high : v.low; }
  f32 limit(u32 side, f32 val) const {
    RangeSliderValue v = pair();
    return side ? iw::max(scale.snap(val), high_floor(v.low)) : iw::min(scale.snap(val), low_ceiling(v.high));
  }
  // Reports every proposal, one equal to the parent's pair included (a cancel restores it).
  void change(u32 side, f32 val) const {
    RangeSliderValue v = pair();
    (side ? v.high : v.low) = val;
    // A synchronous update may replace this slot or unmount the component.
    auto callback = set.slot.get().on_change;
    if (!set.slot.get().prop.set) set.own.set(v);
    if (callback) callback(v);
  }
};

inline Node* RangeSliderRoot(const RangeSliderProps& p) {
  auto h = use_ref(RangeSliderInput{});
  RangeSliderInput& s = h.get();
  s.doc = document();
  s.scale = {p.min, p.max, p.step};
  s.steps = p.min_steps_between;
  bool valid = s.valid_grid(s.scale, &s.whole) && s.steps <= s.whole;
  if (!valid) s.scale.disable_grid();
  s.steps = valid ? p.min_steps_between : 0;
  s.disabled = p.disabled || !valid;
  s.set = overlay::use_controllable_state(p.value, p.default_value, p.on_value_change).set;
  s.rail = use_ref((Element*)nullptr);
  s.handle[0] = use_ref((Element*)nullptr);
  s.handle[1] = use_ref((Element*)nullptr);
  RangeSliderValue v = s.pair();
  // Once the displayed endpoints separate, the grabbed thumb owns the drag.
  if (v.low != v.high) s.choose_on_move = false;
  Node* low = slider_semantics(slider_thumb(s.handle[0], true), h, 0, p.low_label, s.scale.min, s.low_ceiling(v.high));
  Node* high = slider_semantics(slider_thumb(s.handle[1], false), h, 1, p.high_label, s.high_floor(v.low), s.scale.max);
  Node* rail = slider_track(s.rail, false, s.scale.percent(v.low), s.scale.percent(v.high), low, high);
  Node* root = slider_surface(rail)->data("slot", "range-slider");
  if (s.disabled) root->disabled();
  // The gesture focuses the nearest thumb even on a track press. Do not let the
  // default focus-on-press action subsequently blur it for pressing the track.
  root->on_pointer_down([](Event& e) { if (e.button == platform::MouseButton::Left) e.prevent_default(); });
  return slider_drag(h).bind(root);
}

}  // namespace detail

inline Node* RangeSlider(const RangeSliderProps& p) { return component(detail::RangeSliderRoot, p); }

}  // namespace iw::ui::components
