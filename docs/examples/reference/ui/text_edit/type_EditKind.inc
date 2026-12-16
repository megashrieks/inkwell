#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

auto example(TextEdit* e, TextSelection after) {
  return edit_replace(e, 1, 1, "Notes", EditKind::Typing, after);
}
