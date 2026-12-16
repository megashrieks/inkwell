#include "ui/components/toggle_group.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

decltype(auto) example(const ToggleGroupItemProps& self) {
  return self.operator==(ToggleGroupItemProps{.value = "bold", .label = "Bold"});
}
