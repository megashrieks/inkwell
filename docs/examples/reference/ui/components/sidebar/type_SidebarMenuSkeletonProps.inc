#include "ui/components/sidebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex w-60 flex-col gap-1 rounded-md border border-sidebar-border bg-sidebar p-2",
      SidebarMenuSkeleton({.show_icon = true}),
      SidebarMenuSkeleton({}));
}
