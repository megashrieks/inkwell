#pragma once
#include "section.h"

namespace gallery {

inline Node* RangeSliderExamples() {
  auto prices = use_state(RangeSliderValue{500, 2000});
  auto v = prices.get();
  return div("flex w-80 flex-col gap-6",
    div("flex flex-col gap-1", txt("text-sm font-medium", fmt("Price: %g to %g credits", (f64)v.low, (f64)v.high)),
      RangeSlider({.value = v, .max = 5000, .step = 100, .min_steps_between = 1,
                       .on_value_change = [prices](RangeSliderValue next) { prices.set(next); }})),
    div("flex flex-col gap-1", txt("text-sm font-medium", "Right-to-left interval"),
      RangeSlider({.default_value = {25, 80}, .low_label = "Interval start", .high_label = "Interval end"}))->attr("dir", "rtl"),
    div("flex flex-col gap-1", txt("text-sm text-muted-foreground", "Locked interval"),
      RangeSlider({.value = RangeSliderValue{35, 65}, .low_label = "Locked minimum", .high_label = "Locked maximum", .disabled = true})));
}

}  // namespace gallery
