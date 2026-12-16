#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return component(+[]() { return txt("text-sm font-medium text-foreground", "Ready"); });
}
