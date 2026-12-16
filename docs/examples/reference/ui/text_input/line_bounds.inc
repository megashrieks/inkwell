#include "ui/text_input.h"

using namespace iw;
using namespace iw::ui;

void example(TextInput* input, Element* field, V2 window_point, Array<Rect>* boxes) {
  const u32 at = text_field_offset_at(input, field, window_point);
  u32 begin = 0, end = 0;
  text_field_line(input, field, at, &begin, &end);
  text_field_range_rects(input, field, begin, end, boxes);
}
