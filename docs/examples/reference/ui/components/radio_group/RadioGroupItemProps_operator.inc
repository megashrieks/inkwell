#include "ui/components/radio_group.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

decltype(auto) example(const RadioGroupItemProps& self) {
  return self.operator==(RadioGroupItemProps{.value = "weekly"});
}
