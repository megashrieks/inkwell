#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto outline = use_state(true);
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-52 h-28 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click here")->attr("id", "label-area")),
          ContextMenuContent({.classes = "w-48"},
              ContextMenuLabel({}, "Document"),
              ContextMenuItem({}, "Rename"),
              ContextMenuSeparator({}),
              ContextMenuLabel({.inset = true}, "Display"),
              ContextMenuCheckboxItem({
                      .checked = outline.get(),
                      .on_checked_change = [outline](bool v) { outline.set(v); }},
                  "Show outline"))));
}
