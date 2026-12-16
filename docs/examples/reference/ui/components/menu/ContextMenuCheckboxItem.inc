#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto wrap = use_state(true);
  auto lines = use_state(true);
  auto ws = use_state(false);
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-52 h-28 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click editor")->attr("id", "editor")),
          ContextMenuContent({.classes = "w-48"},
              ContextMenuCheckboxItem({
                      .checked = wrap.get(),
                      .on_checked_change = [wrap](bool v) { wrap.set(v); },
                      .on_select = [](Event& e) { e.prevent_default(); }},
                  "Word wrap"),
              ContextMenuCheckboxItem({
                      .checked = lines.get(),
                      .on_checked_change = [lines](bool v) { lines.set(v); },
                      .on_select = [](Event& e) { e.prevent_default(); }},
                  "Line numbers"),
              ContextMenuCheckboxItem({
                      .checked = ws.get(),
                      .on_checked_change = [ws](bool v) { ws.set(v); },
                      .on_select = [](Event& e) { e.prevent_default(); }},
                  "Whitespace"))));
}
