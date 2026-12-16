#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("w-60 rounded-md border border-sidebar-border bg-sidebar text-sidebar-foreground",
      SidebarFooter({.classes = "gap-0.5"},
          txt("px-2 text-sm font-medium", "Maya Lin"),
          txt("px-2 text-xs text-sidebar-foreground/70", "maya@example.com")));
}
