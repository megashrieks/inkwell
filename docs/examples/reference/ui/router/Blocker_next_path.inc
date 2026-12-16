#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Blocker& self) {
  return self.next_path();
}
