#include "text/fonts.h"

using namespace iw;
using namespace iw::text;

auto example(FontCollection* c, Str path) {
  return fonts_add(c, Generic::Sans, true, path);
}
