#include "ui/dom.h"

using namespace iw;
using namespace iw::ui;

auto example(const Element* el) {
  return find_attr(el, "data-state");
}
