#include "base/date.h"

using namespace iw;

decltype(auto) example(const Date& self) {
  return self.operator==(Date{2026, 6, 12});
}
