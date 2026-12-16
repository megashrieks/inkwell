#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto sort = use_state(String("updated"));
  return div("flex justify-center pt-4",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Sort")),
          DropdownMenuContent({.classes = "w-44"},
              MenuRadioGroup({
                      .value = sort.get().str(),
                      .on_value_change = [sort](Str v) { sort.set(String(v)); }},
                  MenuRadioItem({.value = "updated"}, "Last modified"),
                  MenuRadioItem({.value = "name"}, "Name"),
                  MenuRadioItem({.value = "size"}, "File size")))));
}
