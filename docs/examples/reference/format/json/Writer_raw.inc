#include "format/json.h"

using namespace iw;
using namespace iw::json;

decltype(auto) example(Writer& self) {
  return self.raw("{\"ok\":true}");
}
