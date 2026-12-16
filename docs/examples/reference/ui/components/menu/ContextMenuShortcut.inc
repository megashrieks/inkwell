#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-52 h-28 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click pane")->attr("id", "pane")),
          ContextMenuContent({.classes = "w-48"},
              ContextMenuItem({}, "Back", ContextMenuShortcut({}, "Alt+Left")),
              ContextMenuItem({}, "Forward", ContextMenuShortcut({}, "Alt+Right")),
              ContextMenuItem({}, "Reload", ContextMenuShortcut({}, "Ctrl+R")))));
}
