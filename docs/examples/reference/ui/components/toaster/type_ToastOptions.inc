#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

ToastOptions example() {
  return {
      .description = "Daily snapshot at 02:00 UTC.",
      .action = {.label = "Undo", .on_click = [](Event&) {}},
      .duration = 5000,
  };
}
