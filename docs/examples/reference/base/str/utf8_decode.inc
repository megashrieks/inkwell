#include "base/str.h"

using namespace iw;

auto example(const char* s, u32* cp) {
  return utf8_decode(s, 1, cp);
}
