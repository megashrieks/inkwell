#include "base/base.h"

using namespace iw;

void example(Mutex& lock, int& count) { MutexLock held(lock); ++count; }
