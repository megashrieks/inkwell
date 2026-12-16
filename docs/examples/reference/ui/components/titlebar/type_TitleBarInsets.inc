#include "ui/components/titlebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

decltype(auto) example(const TitleBarInsets& self, const TitleBarInsets& arg0) {
  return self.operator==(arg0);
}
