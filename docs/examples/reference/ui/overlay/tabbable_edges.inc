#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

auto example(Element* root, Element** first, Element** last) {
  return tabbable_edges(root, first, last);
}
