#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

decltype(auto) example(const HitRegion& self, const HitRegion& arg0) {
  return self.operator==(arg0);
}
