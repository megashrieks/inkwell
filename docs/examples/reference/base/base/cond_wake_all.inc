#include "base/base.h"

using namespace iw;

auto example(CondVar* c) {
  return cond_wake_all(c);
}
