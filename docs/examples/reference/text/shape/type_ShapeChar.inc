#include "text/shape.h"

using namespace iw;
using namespace iw::text;

auto example(const ShapeParams& p, Slice<const ShapeChar> chars, Array<FaceRef>* faces, Array<Glyph>* out) {
  return shape(p, chars, 1, faces, out);
}
