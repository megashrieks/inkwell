#pragma once
#include "section.h"
#include "ui/components/slider.h"

namespace gallery {

inline Node* SliderExamples() {
  auto amount = use_state(35.f);
  return div("flex w-80 flex-col gap-6",
      div("flex flex-col gap-1", txt("text-sm font-medium", fmt("Blend: %g%%", (f64)amount.get())),
          Slider({.step = 5, .value = amount.get(), .label = "Blend",
            .on_value_change = [amount](f32 v) { amount.set(v); }})),
      div("flex flex-col gap-1", txt("text-sm text-muted-foreground", "Locked preset: 70%"),
          Slider({.default_value = 70, .label = "Locked preset", .disabled = true})),
      div("flex flex-col gap-1", txt("text-sm font-medium", "Right-to-left blend"),
          Slider({.default_value = 25, .label = "Mirrored blend"}))->attr("dir", "rtl"),
      div("flex flex-col gap-1", txt("text-sm font-medium", "Level"),
          Slider({.default_value = 65, .label = "Level", .orientation = Orientation::Vertical})));
}

}  // namespace gallery
