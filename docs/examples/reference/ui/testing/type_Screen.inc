#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

void example() {
  Screen screen;
  screen.mount(+[]() { return el(Tag::Button, "", "Save"); });
  screen.click(screen.get_by_role(Role::Button, "Save"));
}
