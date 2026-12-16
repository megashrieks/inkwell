#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self, const Element* target) {
  return self.index_of(target);
}
