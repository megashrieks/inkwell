#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Router& self) {
  return self.history_length();
}
