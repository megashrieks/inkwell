#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

bool example(const TextLayout* layout, u32 character) {
  return bool(text_level(layout, character) & 1) != text_rtl(layout);
}
