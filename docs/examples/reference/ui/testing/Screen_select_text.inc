#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

bool example(Screen& self) {
  // Bytes [6, 11) of the text: "world".
  return self.select_text(self.get_by_text("Hello world"), 6, 11);
}
