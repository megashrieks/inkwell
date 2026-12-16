#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const StateHandle<int>& self, int v) {
  return self.set(v);
}
