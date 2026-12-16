#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(const Queries& self) {
  return self.get_by_placeholder("Notes");
}
