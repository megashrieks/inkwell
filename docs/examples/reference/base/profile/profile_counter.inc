#include "base/profile.h"

using namespace iw;

auto example(const char* name) {
  return profile_counter(name, 1.0);
}
