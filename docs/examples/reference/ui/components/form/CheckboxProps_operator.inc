#include "ui/components/form.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

decltype(auto) example(const CheckboxProps& self) {
  return self.operator==(CheckboxProps{});
}
