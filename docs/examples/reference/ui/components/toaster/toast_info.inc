#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return toast_info("Update ready", {.description = "Restart to install 1.5.0."});
}
