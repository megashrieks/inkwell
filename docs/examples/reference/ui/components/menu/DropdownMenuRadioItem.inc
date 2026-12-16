#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto zoom = use_state(String("100"));
  return div("flex justify-center pt-4",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Zoom")),
          DropdownMenuContent({.classes = "w-40"},
              DropdownMenuRadioGroup({
                      .value = zoom.get().str(),
                      .on_value_change = [zoom](Str v) { zoom.set(String(v)); }},
                  DropdownMenuRadioItem({.value = "75"}, "75%"),
                  DropdownMenuRadioItem({.value = "100"}, "100%"),
                  DropdownMenuRadioItem({.value = "125"}, "125%"),
                  DropdownMenuRadioItem({.value = "200", .disabled = true}, "200%")))));
}
