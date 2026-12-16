#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Node& self) {
  return self.var("--sidebar-width", "16rem");
}
