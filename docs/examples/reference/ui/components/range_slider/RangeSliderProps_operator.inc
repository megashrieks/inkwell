#include "ui/components/range_slider.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

decltype(auto) example(const RangeSliderProps& self) {
  return self.operator==(RangeSliderProps{});
}
