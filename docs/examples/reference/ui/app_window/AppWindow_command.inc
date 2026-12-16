#include "ui/app_window.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(AppWindow& self) {
  return self.command(WindowCommand::Minimize);
}
