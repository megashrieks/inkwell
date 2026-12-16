#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

struct ChipProps { Str label; };
static Node* Chip(const ChipProps& p) {
  return div("inline-flex items-center rounded-full border border-border bg-secondary px-2.5 py-0.5 text-xs "
             "font-medium text-secondary-foreground",
             p.label);
}

auto example() { return component<Chip>({fmt("item %u", 1u)})->key(1); }
