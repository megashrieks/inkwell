#include "base/date.h"

using namespace iw;

auto example() {
  return days_between(Date{2026, 6, 12}, Date{2026, 6, 12});
}
