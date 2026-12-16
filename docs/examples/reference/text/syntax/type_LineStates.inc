#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

auto example(LineStates* ls) {
  return line_states_edit(ls, 1, 1, 1);
}
