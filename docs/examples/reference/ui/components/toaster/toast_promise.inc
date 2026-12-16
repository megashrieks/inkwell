#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

u32 example() {
  return toast_promise("Saving changes...", [](ToastCompletion done) { done.success("Changes saved"); });
}
