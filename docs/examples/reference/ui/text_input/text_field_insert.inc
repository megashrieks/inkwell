#include "ui/text_input.h"

using namespace iw;
using namespace iw::ui;

auto example(TextInput* ti, Element* el) {
  return text_field_insert(ti, el, "Notes");
}
