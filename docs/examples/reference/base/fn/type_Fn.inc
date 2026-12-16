#include "base/fn.h"

using namespace iw;

void example(int* saved) {
  Fn<void(int)> store = [saved](int value) { *saved = value; };
  store(4);
}
