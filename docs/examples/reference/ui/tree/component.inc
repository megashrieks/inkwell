#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return component(+[](const int& n) {
    return txt("text-sm font-medium text-foreground", fmt("Count: %d", n));
  }, 7);
}
