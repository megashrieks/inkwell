#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

decltype(auto) example(const LineState& self, const LineState& o) {
  return self.operator!=(o);
}
