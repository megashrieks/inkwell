#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

Caret example(const TextLayout* layout, u32 line) {
  Caret left = text_line_edge(layout, line, false), next;
  return text_move_visual(layout, left, 1, &next) ? next : left;
}
