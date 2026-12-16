#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* toggle_panel() {
  SidebarHandle panel = use_sidebar();
  return el(Tag::Button,
      "inline-flex h-8 w-fit items-center rounded-md border border-border bg-background px-3 text-sm font-medium",
      panel.open ? Str("Collapse sidebar") : Str("Expand sidebar"))
      ->attr("type", "button")->on_click([panel] { panel.toggle(); });
}
Node* example() {
  return div("flex h-36 w-[460px] overflow-hidden rounded-lg border border-border",
      SidebarProvider({},
          Sidebar({.label = "Navigation"},
              SidebarContent({},
                  SidebarGroup({},
                      SidebarMenu({},
                          SidebarMenuItem({}, SidebarMenuButton({.active = true}, "Overview")),
                          SidebarMenuItem({}, SidebarMenuButton({}, "Settings")))))),
          SidebarInset({.classes = "justify-start p-4"}, component(toggle_panel))));
}
