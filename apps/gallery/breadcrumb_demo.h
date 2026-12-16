#pragma once
// Breadcrumb (inkwell ui breadcrumb-demo, breadcrumb-separator, breadcrumb-dropdown,
// breadcrumb-ellipsis and breadcrumb-link), and the trail of the gallery's own routes. The links
// are router links (Home and Components lead to the overview of all the components); the menus are
// dropdown menus.
#include "section.h"

namespace gallery {

// the registry's <DropdownMenu> on a breadcrumb item: Documentation, Themes and GitHub.
struct BreadcrumbMenuProps {
  bool ellipsis = false;  // the trigger is the ellipsis (breadcrumb-demo), else "Components" and a chevron
  bool operator==(const BreadcrumbMenuProps&) const = default;
};

inline Node* BreadcrumbMenu(const BreadcrumbMenuProps& p) {
  Node* t = p.ellipsis ? el(Tag::Button, "flex items-center gap-1", BreadcrumbEllipsis({.classes = "size-4"}),
                               el(Tag::Span, "sr-only", "Toggle menu"))
                       : el(Tag::Button,
                               "flex items-center gap-1 [&_svg]:pointer-events-none [&_svg]:shrink-0 "
                               "[&_svg:not([class*='size-'])]:size-3.5",
                               "Components", icon("", icons::ChevronDown));
  return DropdownMenu({}, DropdownMenuTrigger({}, t),
                      DropdownMenuContent({.align = overlay::AnchoredAlign::Start},
                                          DropdownMenuItem({}, "Documentation"), DropdownMenuItem({}, "Themes"),
                                          DropdownMenuItem({}, "GitHub")));
}

// breadcrumb-demo: links, collapsed items behind a menu, the page.
inline Node* BreadcrumbDemo() {
  return Breadcrumb({},
                    BreadcrumbList({}, BreadcrumbItem({}, BreadcrumbLink({.to = "/"}, "Home")), BreadcrumbSeparator(),
                                   BreadcrumbItem({}, component(BreadcrumbMenu, BreadcrumbMenuProps{.ellipsis = true})),
                                   BreadcrumbSeparator(), BreadcrumbItem({}, BreadcrumbLink({.to = "/"}, "Components")),
                                   BreadcrumbSeparator(), BreadcrumbItem({}, BreadcrumbPage({}, "Breadcrumb"))));
}

// breadcrumb-separator: a custom separator.
inline Node* BreadcrumbSeparatorDemo() {
  return Breadcrumb({},
                    BreadcrumbList({}, BreadcrumbItem({}, BreadcrumbLink({.to = "/"}, "Home")),
                                   BreadcrumbSeparator({}, icon("", icons::Slash)),
                                   BreadcrumbItem({}, BreadcrumbLink({.to = "/"}, "Components")),
                                   BreadcrumbSeparator({}, icon("", icons::Slash)),
                                   BreadcrumbItem({}, BreadcrumbPage({}, "Breadcrumb"))));
}

// breadcrumb-dropdown: an item that opens a menu.
inline Node* BreadcrumbDropdownDemo() {
  return Breadcrumb({},
                    BreadcrumbList({}, BreadcrumbItem({}, BreadcrumbLink({.to = "/"}, "Home")),
                                   BreadcrumbSeparator({}, icon("", icons::Slash)),
                                   BreadcrumbItem({}, component(BreadcrumbMenu, BreadcrumbMenuProps{})),
                                   BreadcrumbSeparator({}, icon("", icons::Slash)),
                                   BreadcrumbItem({}, BreadcrumbPage({}, "Breadcrumb"))));
}

// breadcrumb-ellipsis: collapsed items.
inline Node* BreadcrumbEllipsisDemo() {
  return Breadcrumb({},
                    BreadcrumbList({}, BreadcrumbItem({}, BreadcrumbLink({.to = "/"}, "Home")), BreadcrumbSeparator(),
                                   BreadcrumbItem({}, BreadcrumbEllipsis()), BreadcrumbSeparator(),
                                   BreadcrumbItem({}, BreadcrumbLink({.to = "/"}, "Components")),
                                   BreadcrumbSeparator(), BreadcrumbItem({}, BreadcrumbPage({}, "Breadcrumb"))));
}

// breadcrumb-link: router links.
inline Node* BreadcrumbLinkDemo() {
  return Breadcrumb({},
                    BreadcrumbList({}, BreadcrumbItem({}, BreadcrumbLink({.to = "/"}, "Home")), BreadcrumbSeparator(),
                                   BreadcrumbItem({}, BreadcrumbLink({.to = "/"}, "Components")),
                                   BreadcrumbSeparator(), BreadcrumbItem({}, BreadcrumbPage({}, "Breadcrumb"))));
}

// The trail of this page's routes (use_matches), with the gallery's home first.
inline Node* RouteBreadcrumbDemo() {
  Router* r = use_router();
  return RouteBreadcrumb({.home = r ? r->match("/") : nullptr});
}

inline Node* BreadcrumbSections() {
  return div("flex flex-col gap-12",
                section("Breadcrumb", "Links to the levels above the page, the middle ones collapsed into a menu.",
                        component(BreadcrumbDemo)),
                section("Custom separator", "A slash between the items.", component(BreadcrumbSeparatorDemo)),
                section("Dropdown", "An item that opens a menu of its siblings.", component(BreadcrumbDropdownDemo)),
                section("Collapsed", "An ellipsis stands for the items in between.", component(BreadcrumbEllipsisDemo)),
                section("Link component", "Router links: they navigate on a click and with Enter.", component(BreadcrumbLinkDemo)),
                section("From the routes", "RouteBreadcrumb: the matched routes' titles, each linking to its level.",
                        component(RouteBreadcrumbDemo)));
}

}  // namespace gallery
