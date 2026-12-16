#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  static constexpr Context<int> level{1};
  return use_context(level);
}
