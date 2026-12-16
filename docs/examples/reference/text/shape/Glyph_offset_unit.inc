#include "text/shape.h"

using namespace iw;
using namespace iw::text;

decltype(auto) example(const Glyph& self) {
  return self.offset_unit();
}
