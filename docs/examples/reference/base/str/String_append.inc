#include "base/str.h"

using namespace iw;

decltype(auto) example(String& self) {
  return self.append("Notes");
}
