// Arbitrary documents must yield the same end state with or without span output.
#include "text/syntax.cpp"
#include "base/base.cpp"

extern "C" int LLVMFuzzerTestOneInput(const unsigned char* data, size_t size) {
  using namespace iw;
  using namespace syntax;
  if (!size || size > 65536) return 0;
  Lang lang = (Lang)(data[0] % (u8)Lang::Count);
  Str source((const char*)data + 1, size - 1);
  Array<Span> spans;
  IW_ASSERT(highlight(lang, source, &spans) == highlight(lang, source, nullptr));
  u32 last = 0;
  for (const Span& s : spans) {
    IW_ASSERT(s.from >= last && s.from < s.to && s.to <= source.len() && s.tok < Tok::Count);
    last = s.to;
  }
  return 0;
}
