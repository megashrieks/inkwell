#include "format/json.h"

using namespace iw;
using namespace iw::json;

decltype(auto) example(const Value& self) {
  return self.operator[](1);
}
