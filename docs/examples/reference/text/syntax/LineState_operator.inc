#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

decltype(auto) example(const LineState& self, const LineState& arg0) {
  return self.operator==(arg0);
}
