#include "ui/app_window.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(AppWindow& self, Str path) {
  return self.trace_frames(path, 1);
}
