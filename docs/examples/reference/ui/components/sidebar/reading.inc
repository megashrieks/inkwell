#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex h-56 w-[440px] overflow-hidden rounded-lg border border-border",
      SidebarProvider({},
          Sidebar({.label = "Reading"},
              SidebarHeader({}, SidebarInput({.placeholder = "Filter titles"})),
              SidebarSeparator(),
              SidebarContent({},
                  SidebarGroup({},
                      SidebarGroupLabel({}, "Catalog"),
                      SidebarGroupAction({.label = "Add shelf"}, "+"),
                      SidebarMenu({},
                          SidebarMenuItem({},
                              SidebarMenuButton({.active = true}, "Shelves"),
                              SidebarMenuAction({.label = "Edit shelf", .show_on_hover = true}, "Edit"),
                              SidebarMenuSub({},
                                  SidebarMenuSubItem({},
                                      SidebarMenuSubButton({.size = SidebarMenuSubButtonSize::Sm, .href = "#west"}, "West")),
                                  SidebarMenuSubItem({},
                                      SidebarMenuSubButton({.size = SidebarMenuSubButtonSize::Sm, .href = "#east"}, "East")))))))),
          SidebarInset({.classes = "p-4"}, txt("text-sm text-muted-foreground", "West wing shelf"))));
}
