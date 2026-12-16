#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Reducer<int, int>& self, const int& action) {
  return self.dispatch(action);
}
