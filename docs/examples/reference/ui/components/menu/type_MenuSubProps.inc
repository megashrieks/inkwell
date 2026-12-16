#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto sub_open = use_state(false);
  return div("pt-4 pl-6",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "File")),
          DropdownMenuContent({.classes = "w-44", .align = overlay::AnchoredAlign::Start},
              MenuItem({}, "Save"),
              MenuSub({
                      .open = sub_open.get(),
                      .on_open_change = [sub_open](bool v) { sub_open.set(v); }},
                  MenuSubTrigger({}, "Export"),
                  MenuSubContent({.classes = "w-40"},
                      MenuItem({}, "PDF"),
                      MenuItem({}, "Markdown"),
                      MenuItem({}, "Plain text"))),
              DropdownMenuSeparator({}),
              MenuItem({}, "Print"))));
}
