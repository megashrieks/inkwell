#include "base/date.h"

using namespace iw;

decltype(auto) example(const Date& self) {
  return self.valid();
}
