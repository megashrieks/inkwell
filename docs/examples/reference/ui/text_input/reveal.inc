#include "ui/text_input.h"

using namespace iw;
using namespace iw::ui;

TextReveal example(TextInput* input, Element* field, u32 match, u32 end) {
  u32 first = 0, last = 0;
  text_field_visible(input, field, &first, &last);
  if (first <= match && end <= last) return TextReveal::Shown;
  return text_field_reveal(input, field, match, end, true);
}
