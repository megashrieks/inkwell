#include "base/profile.h"

using namespace iw;

auto example(const char* name) {
  return profile_zone_begin(name);
}
