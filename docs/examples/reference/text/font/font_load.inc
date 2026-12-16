#include "text/font.h"

using namespace iw;
using namespace iw::text;

auto example(Font* f, Str path) {
  return font_load(f, path);
}
