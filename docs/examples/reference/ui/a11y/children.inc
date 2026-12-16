#include "ui/a11y.h"

using namespace iw;
using namespace iw::ui;

Element* example(Document* doc) {
  Element* focus = access_focus(doc);
  return focus ? access_parent(doc, focus) : nullptr;
}
bool consistent_ends(const Document* doc, Element* group) {
  if (!access_child_count(doc, group)) return !access_first_child(doc, group) && !access_last_child(doc, group);
  Element* first = access_first_child(doc, group);
  Element* second = access_next_sibling(doc, first);
  return !second || access_prev_sibling(doc, second) == first;
}
