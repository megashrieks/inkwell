#include "text/syntax.h"

using namespace iw;
using namespace iw::syntax;

auto example(LineStates* ls, const Fn<Str(u32)>& line, Array<Span>* scratch,
             const Fn<void(u32, Slice<const Span>)>& sink) {
  return line_states_update(ls, 40, line, scratch, sink);
}
