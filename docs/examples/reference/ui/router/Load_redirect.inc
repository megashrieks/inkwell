#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Load& self) {
  return self.redirect("Notes");
}
