#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

bool example(Screen& self) {
  self.select_text(self.get_by_text("Hello world"), 0, 5);
  return self.selected_text().str() == "Hello";
}
