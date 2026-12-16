#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

auto example(TextEdit* e, const EditMark& m) {
  return edit_rollback(e, m, "Notes");
}
