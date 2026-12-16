#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto author = use_state(true);
  auto updated = use_state(true);
  auto tags = use_state(false);
  return div("flex justify-center pt-4",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Columns")),
          DropdownMenuContent({.classes = "w-44"},
              DropdownMenuCheckboxItem({
                      .checked = author.get(),
                      .on_checked_change = [author](bool v) { author.set(v); },
                      .on_select = [](Event& e) { e.prevent_default(); }},
                  "Author"),
              DropdownMenuCheckboxItem({
                      .checked = updated.get(),
                      .on_checked_change = [updated](bool v) { updated.set(v); },
                      .on_select = [](Event& e) { e.prevent_default(); }},
                  "Updated"),
              DropdownMenuCheckboxItem({
                      .checked = tags.get(),
                      .on_checked_change = [tags](bool v) { tags.set(v); },
                      .on_select = [](Event& e) { e.prevent_default(); }},
                  "Tags"))));
}
