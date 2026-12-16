#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto pub = use_state(true);
  return div("pt-4 pl-6",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Share")),
          DropdownMenuContent({.classes = "w-44", .align = overlay::AnchoredAlign::Start},
              MenuCheckboxItem({
                      .checked = pub.get(),
                      .on_checked_change = [pub](bool v) { pub.set(v); }},
                  "Public link"),
              MenuSub({},
                  MenuSubTrigger({.inset = true}, "Invite"),
                  MenuSubContent({.classes = "w-40"},
                      MenuItem({}, "Email"),
                      MenuItem({}, "Copy link"))),
              MenuSub({},
                  MenuSubTrigger({.inset = true, .disabled = true}, "Transfer"),
                  MenuSubContent({},
                      MenuItem({}, "Another team"))))));
}
