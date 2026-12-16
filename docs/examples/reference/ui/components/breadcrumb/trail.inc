#include "ui/components/breadcrumb.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

// Mount under a RouterProvider, so that a click on the link goes to /shelves.
Node* example() {
  return Breadcrumb({},
      BreadcrumbList({},
          BreadcrumbItem({}, BreadcrumbLink({.to = "/shelves", .end = true}, "Shelves")),
          BreadcrumbSeparator(),
          BreadcrumbItem({}, BreadcrumbEllipsis()),
          BreadcrumbSeparator({}, "/"),
          BreadcrumbItem({}, BreadcrumbPage({}, "West"))));
}
