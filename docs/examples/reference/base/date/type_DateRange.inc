#include "base/date.h"

using namespace iw;

decltype(auto) example(const DateRange& self) {
  return self.operator==(DateRange{});
}
