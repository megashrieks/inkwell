#include "ui/components/slider.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex items-end gap-6 p-2",
      div("flex w-64 flex-col gap-3",
          div("flex flex-col gap-1",
              div("flex justify-between text-xs text-muted-foreground", txt("", "Volume"), txt("", "40%")),
              Slider(SliderProps{.default_value = 40, .label = "Volume"})),
          div("flex flex-col gap-1",
              div("flex justify-between text-xs text-muted-foreground", txt("", "Locked limit"), txt("", "70%")),
              Slider(SliderProps{.default_value = 70, .label = "Locked limit", .disabled = true}))),
      div("flex flex-col items-center gap-1",
          Slider(SliderProps{.default_value = 65, .label = "Gain", .orientation = Orientation::Vertical}),
          txt("text-xs text-muted-foreground", "Gain")));
}

