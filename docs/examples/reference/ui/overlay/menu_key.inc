#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

auto example(Document* doc, Element* root, Event& e) {
  return menu_key(doc, root, e, 1);
}
