#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.scroll_to_offset(1.0);
}
