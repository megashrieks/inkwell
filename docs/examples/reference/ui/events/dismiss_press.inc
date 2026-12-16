#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

void example(Document* doc, const Event& press, const Element* removed_panel) {
  if (press_active(doc, press.press)) end_press_on(doc, removed_panel);
}
