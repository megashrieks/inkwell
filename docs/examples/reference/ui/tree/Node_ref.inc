#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Node& self, Ref<Element*> r) {
  return self.ref(r);
}
