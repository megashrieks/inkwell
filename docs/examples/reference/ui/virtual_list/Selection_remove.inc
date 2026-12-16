#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Selection& self, IndexRange r) {
  return self.remove(r);
}
