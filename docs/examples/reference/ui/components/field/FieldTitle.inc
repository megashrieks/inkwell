#include "ui/components/button.h"
#include "ui/components/field.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Field({}, FieldTitle({}, "Workspace role"),
      FieldDescription({}, "Applies to every folder in this space."),
      div("flex gap-2", Button({.size = ButtonSize::Sm}, "Editor"),
             Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Viewer")));
}
