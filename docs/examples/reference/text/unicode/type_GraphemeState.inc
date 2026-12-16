#include "text/unicode.h"

using namespace iw;
using namespace iw::text;

auto example(GraphemeState* s) {
  return grapheme_step(s, 1);
}
