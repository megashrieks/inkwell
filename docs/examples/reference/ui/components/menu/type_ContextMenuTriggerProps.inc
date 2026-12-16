#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-4 flex gap-3",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-44 h-24 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Active note")->attr("id", "note-card")),
          ContextMenuContent({.classes = "w-44"},
              ContextMenuItem({}, "Rename"),
              ContextMenuItem({}, "Pin note"),
              ContextMenuItem({}, "Archive"))),
      ContextMenu({},
          ContextMenuTrigger({.disabled = true},
              div("w-44 h-24 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground opacity-50",
                  "Locked note")),
          ContextMenuContent({},
              ContextMenuItem({}, "Rename"))));
}
