#include "ui/runtime.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Runtime& self) {
  return self.anim_wake_at();
}
