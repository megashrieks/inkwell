#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

ToastButton example() {
  return {.label = "Undo", .on_click = [](Event& e) { e.prevent_default(); }};
}
