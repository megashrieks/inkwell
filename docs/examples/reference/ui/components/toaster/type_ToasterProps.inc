#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  use_effect([] {
    toast("Backup scheduled",
          {.description = "Daily snapshot at 02:00 UTC.",
           .action = {.label = "Undo", .on_click = [](Event&) {}}});
    toast_success("Release published", {.description = "Version 1.4.2 is live."});
    toast_warning("Disk space low", {.description = "Less than 2 GB free on volume."});
  });
  return Toaster({
                           .position = ToastPosition::BottomRight,
                           .expand = true,
                           .close_button = true,
                           .rich_colors = true,
                           .duration = kToastForever,
                           .gap = 12,
                           .offset = 16,
                       });
}
