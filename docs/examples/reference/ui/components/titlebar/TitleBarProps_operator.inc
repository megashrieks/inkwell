#include "ui/components/titlebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

decltype(auto) example(const TitleBarProps& self) {
  return self.operator==(TitleBarProps{});
}
