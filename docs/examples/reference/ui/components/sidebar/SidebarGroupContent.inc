#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("w-60 rounded-md border border-sidebar-border bg-sidebar text-sidebar-foreground",
      SidebarGroup({},
          SidebarGroupLabel({}, "Library"),
          SidebarGroupContent({},
              SidebarMenu({},
                  SidebarMenuItem({}, SidebarMenuButton({}, "Documents")),
                  SidebarMenuItem({}, SidebarMenuButton({}, "Templates"))))));
}
