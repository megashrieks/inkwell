#include "ui/gesture.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Drag& self, Node* n) {
  return self.bind(n);
}
