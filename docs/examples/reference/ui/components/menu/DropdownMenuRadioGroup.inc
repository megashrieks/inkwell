#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto mode = use_state(String("system"));
  return div("flex justify-center pt-4",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Appearance")),
          DropdownMenuContent({.classes = "w-44"},
              DropdownMenuRadioGroup({
                      .value = mode.get().str(),
                      .on_value_change = [mode](Str v) { mode.set(String(v)); }},
                  DropdownMenuRadioItem({.value = "light"}, "Light"),
                  DropdownMenuRadioItem({.value = "dark"}, "Dark"),
                  DropdownMenuRadioItem({.value = "system"}, "System")))));
}
