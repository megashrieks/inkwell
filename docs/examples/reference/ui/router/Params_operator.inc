#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Params& self) {
  return self.operator[]("notes");
}
