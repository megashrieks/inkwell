#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Load& self, Fn<void()> fn) {
  return self.on_cancel(fn);
}
