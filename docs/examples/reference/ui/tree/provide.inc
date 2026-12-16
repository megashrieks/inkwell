#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

static constexpr Context<int> level{1};
static Node* LevelBadge() {
  return div("inline-flex items-center rounded-md border border-border bg-card px-3 py-1.5 text-sm font-medium "
             "text-foreground",
             fmt("Level %d", use_context(level)));
}

auto example() { return provide(level, 2, component<LevelBadge>()); }
