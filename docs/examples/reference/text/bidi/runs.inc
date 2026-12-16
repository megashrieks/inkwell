#include "text/bidi.h"

using namespace iw;
using namespace iw::text;

void example(u32 (&order)[2]) {
  const u8 levels[] = {1, 2};
  bidi_reorder_runs(levels, 2, order);
}
bool needs_levels(u32 cp) { return bidi_class_is_rtl_or_explicit(char_bidi_class(cp)); }
u32 mirrored_or_self(u32 cp) { const u32 mirror = char_mirror(cp); return mirror ? mirror : cp; }
