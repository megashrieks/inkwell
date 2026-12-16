#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

auto example(String* out_text, Array<AnsiSpan>* out) {
  return ansi_parse("\x1b[1;32mPASS\x1b[0m 42 tests", out_text, out);
}
