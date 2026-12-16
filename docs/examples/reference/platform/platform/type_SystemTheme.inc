#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

decltype(auto) example(const SystemTheme& self, const SystemTheme& arg0) {
  return self.operator==(arg0);
}
