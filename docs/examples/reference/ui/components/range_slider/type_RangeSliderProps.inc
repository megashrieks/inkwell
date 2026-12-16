#include "ui/components/range_slider.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex w-80 flex-col gap-4",
      div("flex flex-col gap-1",
          div("flex justify-between text-sm",
              txt("font-medium", "Budget"),
              txt("text-muted-foreground", "$500 to $2,000")),
          RangeSlider(RangeSliderProps{
                              .min = 0,
                              .max = 5000,
                              .step = 100,
                              .min_steps_between = 5,
                              .default_value = RangeSliderValue{500, 2000},
                              .low_label = "Minimum budget",
                              .high_label = "Maximum budget",
                          })),
      div("flex flex-col gap-1",
          div("flex justify-between text-sm",
              txt("font-medium", "Locked window"),
              txt("text-muted-foreground", "20 to 80")),
          RangeSlider(RangeSliderProps{.default_value = RangeSliderValue{20, 80}, .disabled = true})));
}
