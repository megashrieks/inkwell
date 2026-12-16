#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto starred = use_state(true);
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-36 h-24 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click doc")->attr("id", "doc")),
          ContextMenuContent({.classes = "w-44"},
              ContextMenuCheckboxItem({
                      .checked = starred.get(),
                      .on_checked_change = [starred](bool v) { starred.set(v); }},
                  "Starred"),
              ContextMenuSub({},
                  ContextMenuSubTrigger({.inset = true}, "Share"),
                  ContextMenuSubContent({.classes = "w-40"},
                      ContextMenuItem({}, "Copy link"),
                      ContextMenuItem({}, "Email"))),
              ContextMenuSub({},
                  ContextMenuSubTrigger({.inset = true, .disabled = true}, "Lock"),
                  ContextMenuSubContent({},
                      ContextMenuItem({}, "Read only"))))));
}
