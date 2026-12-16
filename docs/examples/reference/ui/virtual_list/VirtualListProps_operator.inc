#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListProps& self, const VirtualListProps& o) {
  return self.operator==(o);
}
