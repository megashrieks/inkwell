#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

#if IW_DEBUG
bool example(const Screen& screen) {
  static const Str order[] = {"Page", "Counter"};
  return screen.expect_rendered(Slice<const Str>{order, 2});
}
#endif
