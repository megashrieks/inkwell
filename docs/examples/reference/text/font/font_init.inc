#include "text/font.h"

using namespace iw;
using namespace iw::text;

auto example(Font* f, const u8* data) {
  return font_init(f, data, 1);
}
