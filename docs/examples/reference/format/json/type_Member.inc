#include "format/json.h"

using namespace iw;
using namespace iw::json;

auto example(Arena& a, Slice<const Member> members) {
  return make_object(a, members);
}
