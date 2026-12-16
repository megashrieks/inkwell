#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const TextLayout* t, V2 p) {
  return text_hit(t, p);
}
