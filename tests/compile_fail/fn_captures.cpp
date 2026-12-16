// Checked by clang -verify: the capture errors quoted in docs/guide/gallery.md name the fix.
#include "base/fn.h"
#include "base/str.h"

namespace iw {
struct Big {
  u64 words[8];
};
Fn<void()> TooLarge(Big big) {
  // expected-error@base/fn.h:* {{Fn: captures too large, capture ids instead of objects}}
  return [big] { (void)big; };
}

void Owning(const String& name) {
  // expected-error@+2 {{String does not copy implicitly: call .clone() for a copy; in a callback, capture a state handle or an id instead (Fn captures must be trivially copyable)}}
  // expected-error@base/fn.h:* {{Fn: captures must be trivially copyable (ids and values, not owning objects)}}
  Fn<void()> f = [name] { (void)name.len(); };
  (void)f;
}

// Floating point and padding compile: Fn clears the padding, so equal captures have equal bytes.
Fn<void()> Fade(f32 opacity) {
  return [opacity] { (void)opacity; };
}
Fn<void()> Pick(bool* p, bool flag) {
  return [p, flag] { *p = flag; };
}
}  // namespace iw
