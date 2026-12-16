#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return use_memo([] { return 12 * 8; });
}
