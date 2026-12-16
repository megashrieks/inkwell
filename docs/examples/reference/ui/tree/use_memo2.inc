#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  auto count = use_state(2);
  return use_memo([&] { return count.get() * 2; }, count.get());
}
