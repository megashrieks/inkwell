#include "ui/runtime.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Runtime& self, gpu::Backend* backend) {
  return self.trim_idle(backend);
}
