#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const IndexRange& self) {
  return self.contains(1);
}
