#include "ui/components/layout.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  static constexpr Str kTags[] = {
      "v1.18.0", "v1.17.2", "v1.17.1", "v1.17.0",
      "v1.16.4", "v1.16.3", "v1.16.2", "v1.16.1",
  };
  return ScrollArea({.classes = "h-44 w-56 rounded-md border bg-card"},
      div("p-3",
             div("mb-2 text-xs font-medium text-muted-foreground", "Release tags"),
             repeat(IW_COUNT(kTags), [&](u32 i) {
               Str tag = kTags[i];
               return div("flex flex-col",
                             div("py-1.5 text-sm", tag),
                             i + 1 < IW_COUNT(kTags) ? Separator({.classes = "h-px bg-border"}) : nullptr)
                   ->key(tag);
             })));
}
