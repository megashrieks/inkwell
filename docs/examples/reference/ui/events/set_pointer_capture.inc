#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(Document* doc, Element* el) {
  return set_pointer_capture(doc, el);
}
