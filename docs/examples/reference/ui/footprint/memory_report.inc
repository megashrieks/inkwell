#include "ui/footprint.h"

using namespace iw;
using namespace iw::ui;

auto example(Runtime* rt, gpu::Backend* backend, String* out) {
  return memory_report(rt, backend, out);
}
