#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(const platform::Event& e) {
  return wheel_delta(e);
}
