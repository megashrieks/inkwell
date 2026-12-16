#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

auto example(const Route& r, Slice<const Str> values, String* out) {
  return route_path(r, values, out);
}
