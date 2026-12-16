#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto density = use_state(String("comfortable"));
  return div("flex justify-center pt-4",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Density")),
          DropdownMenuContent({.classes = "w-44"},
              MenuRadioGroup({
                      .value = density.get().str(),
                      .on_value_change = [density](Str v) { density.set(String(v)); }},
                  MenuRadioItem({.value = "comfortable"}, "Comfortable"),
                  MenuRadioItem({.value = "compact"}, "Compact"),
                  MenuRadioItem({.value = "touch", .disabled = true}, "Touch")))));
}
