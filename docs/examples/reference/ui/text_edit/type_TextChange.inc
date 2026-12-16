#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

auto example(TextEdit* e, TextChange* out) {
  return edit_undo(e, out);
}
