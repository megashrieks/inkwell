#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

Node* example() {
  static constexpr auto nav_page = +[]() -> Node* {
    constexpr Str kLink =
        "rounded-md px-3 py-1.5 text-sm text-muted-foreground transition-colors "
        "data-[active=true]:bg-accent data-[active=true]:font-medium data-[active=true]:text-accent-foreground";
    return el(Tag::Nav, "flex items-center gap-1 rounded-lg border border-border bg-card p-1.5",
                Link({.to = "/", .classes = kLink, .end = true}, "Home"),
                Link({.to = "/notes", .classes = kLink}, "Notes"),
                Link({.to = "/archive", .classes = kLink}, "Archive"));
  };
  static constexpr Route kNotes = {.path = "/notes", .component = nav_page};
  static constexpr const Route* kRoutes[] = {&kNotes};
  static Router router(kRoutes, {.initial = "/notes"});
  return RouterProvider(&router);
}
