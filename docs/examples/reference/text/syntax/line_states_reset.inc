#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

auto example(LineStates* ls) {
  return line_states_reset(ls, Lang::Cpp, 120);
}
