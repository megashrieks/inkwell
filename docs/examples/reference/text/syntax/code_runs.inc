#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

auto example(Slice<const Span> spans, Array<text::ColorRun>* out) {
  return code_runs("int x = 1; // one", spans, 0, false, out);
}
