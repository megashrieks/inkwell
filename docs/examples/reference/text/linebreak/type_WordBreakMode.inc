#include "text/linebreak.h"

using namespace iw;
using namespace iw::text;

auto example(LineBreaker* lb) {
  return linebreak_init(lb, WordBreakMode::Normal);
}
