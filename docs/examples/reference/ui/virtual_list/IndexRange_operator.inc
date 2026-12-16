#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const IndexRange& self, const IndexRange& arg0) {
  return self.operator==(arg0);
}
