#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return toast_success("Release published", {.description = "Version 1.4.2 is live."});
}
