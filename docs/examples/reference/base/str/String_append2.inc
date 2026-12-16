#include "base/str.h"

using namespace iw;

decltype(auto) example(String& self, char c) {
  return self.append(c);
}
