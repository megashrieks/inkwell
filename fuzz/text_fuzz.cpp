// libFuzzer target: text segmentation runs on whatever text users type, paste or open. Arbitrary
// bytes (malformed UTF-8 included) go through grapheme clustering (UAX #29) and line breaking
// (UAX #14 in every word-break mode). Grapheme boundaries must advance and stay inside the text.
#include "base/base.h"
#include "text/linebreak.h"
#include "text/unicode.h"

using namespace iw;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  Str s((const char*)data, size);
  for (usize i = 0; i < s.len();) {
    usize next = text::grapheme_next(s, i);
    IW_CHECK(next > i && next <= s.len());
    i = next;
  }
  for (u32 mode = 0; mode < 3; mode++) {
    for (u32 chromium = 0; chromium < 2; chromium++) {
      text::LineBreaker lb;
      text::linebreak_init(&lb, (text::WordBreakMode)mode, chromium != 0);
      for (usize i = 0; i < s.len();) {
        u32 cp;
        i += utf8_decode(s.ptr + i, s.len() - i, &cp);
        (void)text::linebreak_step(&lb, cp);
      }
    }
  }
  return 0;
}

#include "text/linebreak.cpp"
#include "base/base.cpp"
