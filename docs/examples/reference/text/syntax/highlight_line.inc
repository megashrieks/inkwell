#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

auto example(LineState state, Array<Span>* out) {
  return highlight_line(Lang::Cpp, state, "/* continued comment", 0, out);
}
