#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Ui& self, u64* due) {
  return self.next_timer(due);
}
