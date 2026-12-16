#include "text/font.h"

using namespace iw;
using namespace iw::text;

auto example(const Font& f, String* out) {
  return font_name(f, 1, out);
}
