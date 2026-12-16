#include "ui/components/slider.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

decltype(auto) example(const SliderProps& self) {
  return self.operator==(SliderProps{.default_value = 40, .label = "Volume"});
}
