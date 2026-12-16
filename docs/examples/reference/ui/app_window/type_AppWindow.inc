#include "ui/app_window.h"

using namespace iw;
using namespace iw::ui;

bool example(AppWindow& app) {
  if (!app.open({.title = "Notes", .width = 720, .height = 480})) return false;
  app.show();
  return true;
}
