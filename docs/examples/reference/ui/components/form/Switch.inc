#include "ui/components/form.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return div(
      "flex flex-col gap-3",
      div("flex items-center gap-3", Switch({.default_checked = true, .id = "sw-auto"}),
             Label({.for_id = "sw-auto"}, "Auto-save drafts")),
      div("flex items-center gap-3", Switch({.id = "sw-offline"}),
             Label({.for_id = "sw-offline"}, "Offline mode")),
      div("flex items-center gap-3", Switch({.default_checked = true, .size = SwitchSize::Sm, .id = "sw-compact"}),
             Label({.for_id = "sw-compact"}, "Compact sidebar (small)")),
      div("flex items-center gap-3", Switch({.invalid = true, .id = "sw-alerts"}),
             Label({.for_id = "sw-alerts"}, "Desktop alerts")),
      div("flex items-center gap-3", Switch({.disabled = true, .id = "sw-policy"}),
             Label({.for_id = "sw-policy"}, "Share telemetry (locked)")));
}
