#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

u32 example() {
  return toast_promise("Sending report...", [](ToastCompletion done) { done.success("Report sent"); });
}
