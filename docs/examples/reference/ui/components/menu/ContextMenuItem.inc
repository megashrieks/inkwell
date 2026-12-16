#include "ui/components/menu.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-52 h-28 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click row")->attr("id", "row")),
          ContextMenuContent({.classes = "w-48"},
              ContextMenuItem({}, icon("", icons::FolderOpen), "Open"),
              ContextMenuItem({.inset = true}, "Pin"),
              ContextMenuItem({.disabled = true}, "Restore"),
              ContextMenuSeparator({}),
              ContextMenuItem({.destructive = true}, icon("", icons::Trash), "Remove"))));
}
