#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

auto example(Fn<void()> task) {
  return post(task);
}
