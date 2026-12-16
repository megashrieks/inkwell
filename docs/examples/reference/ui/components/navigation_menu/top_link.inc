#include "ui/components/navigation_menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return NavigationMenu({.label = "Documentation"},
      NavigationMenuList({},
          NavigationMenuItem({},
              NavigationMenuLink({.href = "#overview", .active = true, .classes = kNavigationMenuTriggerStyle}, "Overview")),
          NavigationMenuItem({},
              NavigationMenuLink({.href = "#components", .classes = kNavigationMenuTriggerStyle}, "Components")),
          NavigationMenuItem({},
              NavigationMenuLink({.href = "#themes", .classes = kNavigationMenuTriggerStyle}, "Themes")),
          NavigationMenuItem({},
              NavigationMenuLink({.href = "#changelog", .classes = kNavigationMenuTriggerStyle}, "Changelog"))));
}
