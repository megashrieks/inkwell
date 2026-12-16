#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

bool focus_item(Document* doc, Element* item) { return focus_into_view(doc, item); }
bool reveal_line(Element* field, Rect window_line) {
  return scroll_rect_into_view(field, window_line, ScrollAlign::Nearest);
}
