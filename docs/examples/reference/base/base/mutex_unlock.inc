#include "base/base.h"

using namespace iw;

auto example(Mutex* m) {
  return mutex_unlock(m);
}
