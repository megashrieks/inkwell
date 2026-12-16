#include "base/date.h"

using namespace iw;

auto example(const DateLocale& loc, char* out) {
  return date_format(Date{2026, 6, 12}, "Notes", loc, out, 1);
}
