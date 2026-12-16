#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  auto ready = use_state(false);
  use_timeout([ready] { ready.set(true); }, 200);
}
