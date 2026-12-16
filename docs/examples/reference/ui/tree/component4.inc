#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

static Node* Page() { return txt("text-sm font-medium text-foreground", "Notes"); }

auto example() { return component<Page>(); }
