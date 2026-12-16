#include "format/json.h"

using namespace iw;
using namespace iw::json;

auto example(const Value& a, const Value& b) {
  return equal(a, b);
}
