#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return use_reducer(+[](const int& count, const int& delta) { return count + delta; }, 0);
}
