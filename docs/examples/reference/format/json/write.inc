#include "format/json.h"

using namespace iw;
using namespace iw::json;

auto example(String& out, const Value& v) {
  return write(out, v);
}
