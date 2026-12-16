#include "ui/components/toaster.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

decltype(auto) example(const ToastCompletion& self) {
  return self.success("Backup complete");
}
