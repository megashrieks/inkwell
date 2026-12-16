#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

Node* example() {
  static constexpr auto note_view = +[]() -> Node* {
    return div("rounded-md bg-muted/40 p-3 text-xs text-muted-foreground",
                 "Child route content mounted at Outlet().");
  };
  static constexpr auto docs_layout = +[]() -> Node* {
    return div("flex w-full flex-col gap-2 rounded-lg border border-border bg-card p-3 text-card-foreground",
                 div("flex items-center justify-between text-xs",
                       txt("font-medium text-foreground", "Docs layout"),
                       txt("text-muted-foreground", "/docs/intro")),
                 Outlet({.classes = "block"}));
  };
  static constexpr Route kDocs = {.path = "/docs", .component = docs_layout};
  static constexpr Route kIntro = {.parent = &kDocs, .path = "intro", .component = note_view};
  static constexpr const Route* kRoutes[] = {&kDocs, &kIntro};
  static Router router(kRoutes, {.initial = "/docs/intro"});
  return RouterProvider(&router);
}
