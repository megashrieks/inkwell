#include "ui/components/navigation_menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-6",
      NavigationMenu({.default_value = "catalog",
              .viewport_align = NavigationMenuViewportAlign::Trigger,
              .label = "Collection"},
          NavigationMenuList({},
              NavigationMenuItem({.value = "catalog"},
                  NavigationMenuTrigger({}, "Catalog"),
                  NavigationMenuContent({},
                      div("flex w-64 flex-col gap-1",
                          NavigationMenuLink({.href = "#fiction", .active = true},
                              div("font-medium", "Fiction"),
                              div("text-xs text-muted-foreground", "Novels and short story collections.")),
                          NavigationMenuLink({.href = "#essays"},
                              div("font-medium", "Essays"),
                              div("text-xs text-muted-foreground", "Long-form notes and monographs."))))),
              NavigationMenuItem({.value = "guides"},
                  NavigationMenuTrigger({}, "Guides"),
                  NavigationMenuContent({},
                      div("flex w-52 flex-col gap-1",
                          NavigationMenuLink({.href = "#start"}, "Getting started"),
                          NavigationMenuLink({.href = "#themes"}, "Theming")))),
              NavigationMenuItem({},
                  NavigationMenuLink({.href = "#changelog", .classes = kNavigationMenuTriggerStyle}, "Changelog")),
              NavigationMenuIndicator())));
}
