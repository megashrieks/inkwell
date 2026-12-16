#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

auto example(Array<Span>* out) {
  return highlight(Lang::Cpp, "int count = 42;\nreturn count;", out);
}
