#include "ui/components/layout.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return div(
      "w-64 rounded-md border bg-card p-3 text-sm",
      div("font-medium", "Workspace guide"),
      div("mt-0.5 text-xs text-muted-foreground", "Layout helpers for sections and inline rows."),
      Separator({.decorative = false, .classes = "my-2.5"}),
      div("flex h-5 items-center gap-3 text-xs text-muted-foreground",
             txt("", "Docs"),
             Separator({.orientation = Orientation::Vertical}),
             txt("", "Reference"),
             Separator({.orientation = Orientation::Vertical}),
             txt("", "Changelog")));
}
