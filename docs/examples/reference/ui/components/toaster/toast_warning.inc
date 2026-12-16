#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return toast_warning("Disk space low", {.description = "Less than 2 GB free."});
}
