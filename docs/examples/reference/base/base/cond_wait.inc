#include "base/base.h"

using namespace iw;

auto example(CondVar* c, Mutex* m) {
  return cond_wait(c, m);
}
