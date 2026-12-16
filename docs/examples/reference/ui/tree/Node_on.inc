#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Node& self, Fn<void(Event&)> fn) {
  return self.on(EventType::PointerDown, fn);
}
