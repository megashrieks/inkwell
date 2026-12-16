#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-36 h-24 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click image")->attr("id", "img")),
          ContextMenuContent({.classes = "w-44"},
              ContextMenuSub({},
                  ContextMenuSubTrigger({}, "Save as"),
                  ContextMenuSubContent({.classes = "w-44", .side_offset = 4},
                      ContextMenuItem({}, "PNG"),
                      ContextMenuItem({}, "SVG"),
                      ContextMenuItem({}, "JPEG"))))));
}
