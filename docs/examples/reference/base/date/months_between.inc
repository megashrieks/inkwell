#include "base/date.h"

using namespace iw;

auto example() {
  return months_between(Date{2026, 6, 12}, Date{2026, 6, 12});
}
