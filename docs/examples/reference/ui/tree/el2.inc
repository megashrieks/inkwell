#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return div("flex w-52 flex-col gap-2 rounded-md border border-border bg-card p-3 text-xs text-muted-foreground",
             "Overview", el(Tag::Hr), "Details");
}
