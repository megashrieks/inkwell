#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

Node* example(Node* control, Fn<void(Event&)> handle) {
  return control->on_pointer_leave(handle);
}
