#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualTableProps& self, const VirtualTableProps& o) {
  return self.operator==(o);
}
