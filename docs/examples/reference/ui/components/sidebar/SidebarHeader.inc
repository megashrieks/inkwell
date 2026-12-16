#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("w-60 rounded-md border border-sidebar-border bg-sidebar text-sidebar-foreground",
      SidebarHeader({.classes = "gap-0.5"},
          txt("px-2 text-sm font-semibold", "Studio Docs"),
          txt("px-2 text-xs text-sidebar-foreground/70", "Workspace v2.4")));
}
