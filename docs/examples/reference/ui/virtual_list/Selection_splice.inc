#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Selection& self) {
  return self.splice(1, 1, 1);
}
