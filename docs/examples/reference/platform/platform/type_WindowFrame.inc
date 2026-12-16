#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

decltype(auto) example(const WindowFrame& self, const WindowFrame& arg0) {
  return self.operator==(arg0);
}
