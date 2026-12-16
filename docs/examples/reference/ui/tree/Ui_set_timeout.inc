#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

auto example(Ui& ui) {
  return ui.set_timeout([] { log_info("Ready"); }, 200);
}
