#include "base/str.h"

using namespace iw;

decltype(auto) example(const String& self) {
  return self.clone();
}
