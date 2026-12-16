#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto status = use_state(true);
  auto minimap = use_state(false);
  return div("flex justify-center pt-4",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "View")),
          DropdownMenuContent({.classes = "w-48"},
              MenuCheckboxItem({
                      .checked = status.get(),
                      .on_checked_change = [status](bool v) { status.set(v); },
                      .on_select = [](Event& e) { e.prevent_default(); }},
                  "Status bar"),
              MenuCheckboxItem({.indeterminate = true}, "Side panels"),
              MenuCheckboxItem({
                      .checked = minimap.get(),
                      .on_checked_change = [minimap](bool v) { minimap.set(v); },
                      .on_select = [](Event& e) { e.prevent_default(); }},
                  "Minimap"),
              MenuCheckboxItem({.disabled = true}, "Rulers"))));
}
