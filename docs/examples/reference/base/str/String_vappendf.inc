#include "base/str.h"

using namespace iw;

decltype(auto) example(String& self, const char* fmt, va_list args) {
  return self.vappendf(fmt, args);
}
