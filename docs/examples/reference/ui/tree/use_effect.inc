#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  auto count = use_state(0);
  use_effect([count] { log_info("Count: %d", count.get()); }, count.get());
}
