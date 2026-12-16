#include "ui/a11y.h"

using namespace iw;
using namespace iw::ui;

Rect example(Document* doc, V2 point) {
  Element* hit = access_hit(doc, point);
  Element* node = hit ? access_node_at(doc, hit) : nullptr;
  if (!node || access_hidden(doc, node) || !access_included(doc, node) || access_offscreen(doc, node)) return {};
  return access_bounds(doc, node);
}
