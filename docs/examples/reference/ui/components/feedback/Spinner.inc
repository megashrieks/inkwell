#include "ui/components/button.h"
#include "ui/components/feedback.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return div(
      "flex items-center gap-6",
      Button({.variant = ButtonVariant::Outline, .disabled = true}, Spinner(), "Saving..."),
      div("flex items-center gap-2 text-sm text-muted-foreground", Spinner(), "Syncing"),
      Spinner({.classes = "size-6 text-primary"})->aria("label", "Loading notes"));
}
