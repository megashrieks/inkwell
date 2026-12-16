#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return div("inline-flex items-center gap-3 text-sm text-foreground",
             fragment(txt("font-medium", "Today"), txt("text-muted-foreground", "Tomorrow")));
}
