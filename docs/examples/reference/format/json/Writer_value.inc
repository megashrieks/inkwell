#include "format/json.h"

using namespace iw;
using namespace iw::json;

decltype(auto) example(Writer& self, const Value& v) {
  return self.value(v);
}
