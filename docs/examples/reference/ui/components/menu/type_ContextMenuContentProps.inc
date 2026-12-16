#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-52 h-28 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click preview")->attr("id", "preview")),
          ContextMenuContent({.classes = "w-48", .side = SideRight, .align_offset = -4, .loop = true},
              ContextMenuItem({}, "Open"),
              ContextMenuItem({}, "Reload"),
              ContextMenuSeparator({}),
              ContextMenuItem({}, "View source"))));
}
