// X11 window lifetime and the process-wide AT-SPI application object.
#include "ui/app_window.h"
#include "ui/atspi_service.h"
#include <stdlib.h>

namespace iw::ui {
namespace {
atspi::Service atspi_service;
}

void access_window_open(AppWindow* app) {
  auto& s = atspi_service;
  if (!s.bus) {
    const char* address = getenv("AT_SPI_BUS_ADDRESS");
    if (!address || !*address) return;
    if (!platform::x11_access_connect(
            address,
            [](platform::AccessBus* b) {
              if (b && !atspi_service.start(b)) {
                atspi_service.reset();
                platform::x11_access_disconnect();
              }
            },
            [](platform::DBusMessage* m) { atspi_service.message(m); }, [] { atspi_service.reset(); }))
      return;
  }
  app->access = s.model.attach(&app->rt.doc, &app->rt.text_input);
  platform::x11_access_watch_title(app->window, [](platform::App* owner, Str title) {
    auto* view = static_cast<atspi::View*>(static_cast<AppWindow*>(owner)->access);
    view->set_title(title);
  });
}

void access_window_close(AppWindow* app) {
  if (!app->access) return;
  platform::x11_access_watch_title(app->window, nullptr);
  auto& s = atspi_service;
  s.model.detach((atspi::View*)app->access);
  app->access = nullptr;
  if (!s.model.windows.len) {
    s.reset();
    platform::x11_access_disconnect(); // losing the unique bus name also removes the registry embedding
  }
}
}  // namespace iw::ui
