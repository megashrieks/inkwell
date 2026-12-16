#pragma once
#include "ui/text_input.h"

namespace iw::ui::text_input_detail {
struct VisibleSpan {
  u32 from, to;
};
void visible_ranges(TextInput* ti, Element* el, Array<VisibleSpan>* out);
}
