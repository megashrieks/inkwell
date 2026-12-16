#include "ui/components/breadcrumb.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

// The layout around every page: the trail, then the page under it.
Node* Shell() {
  return div("", RouteBreadcrumb({.classes = "mb-4"}), Outlet());
}

Node* ShelfList() {
  return txt("text-sm", "Pick a shelf.");
}

Node* WestShelf() {
  return txt("text-sm", "Twelve books on this shelf.");
}

constexpr Route kHome{.path = "/", .component = Shell, .title = "Home"};
constexpr Route kShelves{.parent = &kHome, .path = "shelves", .title = "Shelves"};
constexpr Route kShelfList{.parent = &kShelves, .index = true, .component = ShelfList};
constexpr Route kWest{.parent = &kShelves, .path = "west", .component = WestShelf, .title = "West"};
constexpr const Route* kRoutes[] = {&kHome, &kShelves, &kShelfList, &kWest};

// The app makes the router once and shows this component with it:
//   Router router(kRoutes, {.initial = "/shelves/west"});
auto example(Router* router) {
  return RouterProvider(router);
}
