#include "text/bidi.h"

using namespace iw;
using namespace iw::text;

u32 example(u32 (&order)[3]) {
  const u32 letters[] = {0x05d0, '(', ')'};
  BidiClass classes[3];
  BidiBracket brackets[3];
  for (u32 i = 0; i < 3; ++i) {
    classes[i] = char_bidi_class(letters[i]);
    brackets[i] = char_bracket(letters[i]);
  }
  u8 levels[3];
  u8 base = bidi_first_strong(classes, 3);
  base = bidi_resolve(classes, brackets, 3, base == 2 ? kBidiAuto : base, levels);
  bidi_line_levels(classes, 0, 3, base, levels);
  return bidi_reorder(levels, 3, order);
}
