#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-36 h-24 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click file")->attr("id", "file")),
          ContextMenuContent({.classes = "w-44"},
              ContextMenuItem({}, "Open"),
              ContextMenuSub({},
                  ContextMenuSubTrigger({}, "Add tag"),
                  ContextMenuSubContent({.classes = "w-40"},
                      ContextMenuItem({}, "Urgent"),
                      ContextMenuItem({}, "Review"),
                      ContextMenuItem({}, "Done"))))));
}
