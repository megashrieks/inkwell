#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

Node* example() {
  static constexpr auto custom_links = +[]() -> Node* {
    LinkBehavior reading = use_link({.to = "/reading"});
    LinkBehavior drafts = use_link({.to = "/drafts"});
    constexpr Str kItem =
        "rounded-md border border-transparent px-3 py-1.5 text-sm text-muted-foreground "
        "data-[active=true]:border-border data-[active=true]:bg-accent "
        "data-[active=true]:font-medium data-[active=true]:text-accent-foreground";
    return el(Tag::Nav, "flex items-center gap-2 rounded-lg border border-border bg-card p-2",
                link_anchor(el(Tag::A, kItem, "Reading list"), reading),
                link_anchor(el(Tag::A, kItem, "Drafts"), drafts));
  };
  static constexpr Route kReading = {.path = "/reading", .component = custom_links};
  static constexpr const Route* kRoutes[] = {&kReading};
  static Router router(kRoutes, {.initial = "/reading"});
  return RouterProvider(&router);
}
