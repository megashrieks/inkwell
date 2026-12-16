#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Selection& self, const Fn<u32(u32)>& where) {
  return self.remap(1, where);
}
