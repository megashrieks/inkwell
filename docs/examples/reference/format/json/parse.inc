#include "format/json.h"

using namespace iw;
using namespace iw::json;

auto example(Arena& arena, Value* out) {
  return parse("{\"title\":\"Notes\",\"count\":3}", arena, out);
}
