#include "base/base.h"

using namespace iw;

void example(Fn<void()> work) {
  if (Thread* worker = thread_try_start(work, "optional worker")) thread_join(worker);
  else work();
}
