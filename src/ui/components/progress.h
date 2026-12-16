#pragma once
// Progress: a primary fill on a rounded rail. A broken outline marks an
// unknown amount without suggesting a fraction or requiring perpetual motion. Only the
// indicator's translation eases between values; reduced motion puts it in place immediately.
//
//   Progress({.value = 66, .classes = "w-[60%]"});
//
// The reference behavior's attributes: role progressbar, aria-valuemin 0, aria-valuemax max,
// aria-valuenow and aria-valuetext ("66%") while there is a value, and data-state (indeterminate,
// loading or complete), data-value and data-max on both parts. The indicator paints the fraction of max
// it announces (30 of 60 fills half).
#include "ui/components/common.h"

namespace iw::ui::components {

struct ProgressProps {
  f32 value = 0;
  f32 max = 100;
  bool indeterminate = false;  // no value (null in the reference)
  Str classes;
};

constexpr Str kProgress =
    "relative w-full h-2 overflow-hidden rounded-full bg-muted";
inline constexpr Str kProgressIndicator =
    "h-full w-full bg-primary transition-transform";

inline Node* Progress(const ProgressProps& p) {
  static constexpr Str unknown_track = class_literals::join([] {
    return class_literals::parts(kProgress, "border border-dashed border-primary");
  });
  static constexpr Str indicator = class_literals::join([] {
    return class_literals::parts(kProgressIndicator, "translate-x-(--progress-x)");
  });
  f32 max = __builtin_isfinite(p.max) && p.max > 0 ? p.max : 100;
  bool has = !p.indeterminate && __builtin_isfinite(p.value) && p.value >= 0 &&
             p.value <= max;  // invalid values count as none, as in the reference
  f32 v = has ? p.value : 0;
  Str state = !has ? Str("indeterminate") : v == max ? Str("complete") : Str("loading");
  Str value = has ? fmt("%g", (f64)v) : Str();
  Str max_s = fmt("%g", (f64)max);
  f32 percent = v / max * 100;
  Node* bar = div(has ? indicator : Str("h-full w-full translate-x-(--progress-x)"))
                  ->data("slot", "progress-indicator")
                  ->data("state", state)
                  ->data("max", max_s)
                  ->var("--progress-x", fmt("%g%%", (f64)-(100 - percent)));
  Node* root = div(detail::merge(has ? kProgress : unknown_track, p.classes), bar)
                   ->data("slot", "progress")
                   ->role("progressbar")
                   ->aria("valuemax", max_s)
                   ->aria("valuemin", "0")
                   ->data("state", state)
                   ->data("max", max_s);
  if (has) {
    bar->data("value", value);
    root->aria("valuenow", value)
        ->aria("valuetext", fmt("%g%%", (f64)__builtin_roundf(percent)))
        ->data("value", value);
  }
  return root;
}

}  // namespace iw::ui::components
