#include "base/base.h"

using namespace iw;

auto example(Thread* t) {
  return thread_join(t);
}
