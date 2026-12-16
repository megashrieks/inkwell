#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("w-60 rounded-md border border-sidebar-border bg-sidebar p-2 text-sidebar-foreground",
      SidebarMenu({},
          SidebarMenuItem({},
              SidebarMenuButton({.active = true}, icon("", icons::Mail), "Inbox"),
              SidebarMenuBadge({}, "12")),
          SidebarMenuItem({},
              SidebarMenuButton({}, icon("", icons::FileText), "Drafts"),
              SidebarMenuBadge({}, "3"))));
}
