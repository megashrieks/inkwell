#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return toast_error("Upload failed", {.description = "Connection timed out after 30 s."});
}
