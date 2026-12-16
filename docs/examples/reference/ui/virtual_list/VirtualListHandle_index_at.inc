#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.index_at(1.0);
}
