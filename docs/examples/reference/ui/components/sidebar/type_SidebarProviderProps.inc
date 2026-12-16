#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex h-56 w-[520px] overflow-hidden rounded-lg border border-border",
      SidebarProvider({},
          Sidebar({.collapsible = SidebarCollapsible::Icon, .label = "Workspace"},
              SidebarHeader({}, txt("px-2 py-1 text-sm font-semibold", "Studio")),
              SidebarContent({},
                  SidebarGroup({},
                      SidebarGroupLabel({}, "Sections"),
                      SidebarGroupContent({},
                          SidebarMenu({},
                              SidebarMenuItem({},
                                  SidebarMenuButton({.active = true, .label = "Inbox"},
                                      icon("", icons::Mail), "Inbox")),
                              SidebarMenuItem({},
                                  SidebarMenuButton({.label = "Notes"},
                                      icon("", icons::FileText), "Notes")))))),
              SidebarRail({})),
          SidebarInset({.classes = "gap-2 p-4"},
              div("flex items-center gap-2",
                  SidebarTrigger({}),
                  txt("text-sm font-medium", "Inbox")),
              txt("text-sm text-muted-foreground", "Select a section from the sidebar."))));
}
