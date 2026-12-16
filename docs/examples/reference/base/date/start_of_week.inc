#include "base/date.h"

using namespace iw;

auto example() {
  return start_of_week(Date{2026, 6, 12}, 1);
}
