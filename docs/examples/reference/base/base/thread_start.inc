#include "base/base.h"

using namespace iw;

auto example(Fn<void()> fn, const char* name) {
  return thread_start(fn, name);
}
