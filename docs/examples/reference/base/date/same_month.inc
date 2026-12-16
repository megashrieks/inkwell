#include "base/date.h"

using namespace iw;

auto example() {
  return same_month(Date{2026, 6, 12}, Date{2026, 6, 12});
}
