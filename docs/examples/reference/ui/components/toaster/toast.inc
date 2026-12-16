#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return toast("Draft saved", {.description = "Synced 2 files to workspace."});
}
