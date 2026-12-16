#include "text/fonts.h"

using namespace iw;
using namespace iw::text;

auto example(FontCollection* c, FaceRef primary) {
  return fonts_fallback(c, FontStyle{}, primary, 1);
}
