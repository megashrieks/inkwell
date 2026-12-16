#include "ui/footprint.h"

using namespace iw;
using namespace iw::ui;

auto example(const Footprint& f, String* out) {
  return footprint_report(f, out);
}
