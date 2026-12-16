#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  auto count = use_state(0);
  use_interval([count] { count.update([](int& n) { ++n; }); }, 1000);
}
