#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return el(Tag::Button,
            "inline-flex items-center rounded-md border border-border bg-secondary px-3 py-1.5 text-sm font-medium "
            "text-secondary-foreground",
            "Save");
}
