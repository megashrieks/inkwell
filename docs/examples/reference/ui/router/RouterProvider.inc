#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

Node* example() {
  static constexpr auto overview = +[]() -> Node* {
    return div("flex flex-col gap-1",
                 div("text-sm font-medium text-foreground", "Overview"),
                 div("text-xs text-muted-foreground", "Active route rendered inside RouterProvider."));
  };
  static constexpr auto shell = +[]() -> Node* {
    return div(
        "flex w-full overflow-hidden rounded-lg border border-border bg-card text-card-foreground shadow-sm",
        el(Tag::Nav, "flex w-28 flex-col gap-1 border-r border-border bg-muted/40 p-2 text-xs",
             Link({.to = "/",
                   .classes = "rounded px-2 py-1 text-muted-foreground data-[active=true]:bg-accent "
                              "data-[active=true]:font-medium data-[active=true]:text-accent-foreground",
                   .end = true},
                  "Overview"),
             Link({.to = "/settings",
                   .classes = "rounded px-2 py-1 text-muted-foreground data-[active=true]:bg-accent "
                              "data-[active=true]:text-accent-foreground"},
                  "Settings")),
        el(Tag::Main, "flex-1 p-3", Outlet()));
  };
  static constexpr Route kRoot = {.path = "/", .component = shell};
  static constexpr Route kIndex = {.parent = &kRoot, .index = true, .component = overview};
  static constexpr const Route* kRoutes[] = {&kRoot, &kIndex};
  static Router router(kRoutes);
  return RouterProvider(&router);
}
