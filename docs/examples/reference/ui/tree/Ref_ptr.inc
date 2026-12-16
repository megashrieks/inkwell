#include "ui/tree.h"

using namespace iw::ui;

bool increment_if_mounted(Ref<int> count) {
  if (int* value = count.ptr()) {
    ++*value;
    return true;
  }
  return false;  // The component unmounted.
}
