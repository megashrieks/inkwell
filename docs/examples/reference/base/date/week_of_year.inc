#include "base/date.h"

using namespace iw;

auto example() {
  return week_of_year(Date{2026, 6, 12}, 1, 1);
}
