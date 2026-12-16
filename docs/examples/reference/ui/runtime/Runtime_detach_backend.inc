#include "ui/runtime.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Runtime& self, gpu::Backend* backend) {
  return self.detach_backend(backend);
}
