#include "ui/window.h"

using namespace iw;
using namespace iw::ui;

auto example(Document* doc) {
  return window_command(doc, WindowCommand::Minimize);
}
