#include "ui/components/field.h"
#include "ui/components/form.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return FieldGroup({.classes = "w-full"},
      FieldSet({}, FieldLegend({.variant = FieldLegendVariant::Legend}, "Account details"),
               FieldDescription({}, "Shown on shared folders and invitations."),
               Field({}, FieldLabel({.for_id = "display-name"}, "Display name"),
                     Input({.placeholder = "Ana Lin", .id = "display-name"}))),
      FieldSet({}, FieldLegend({.variant = FieldLegendVariant::Label}, "Notification channels"),
               FieldDescription({}, "Choose where updates are sent."),
               FieldGroup({},
                          Field({.orientation = FieldOrientation::Horizontal},
                                Checkbox({.default_checked = true, .id = "ch-email"}),
                                FieldLabel({.for_id = "ch-email", .classes = "font-normal"}, "Email")),
                          Field({.orientation = FieldOrientation::Horizontal}, Checkbox({.id = "ch-desktop"}),
                                FieldLabel({.for_id = "ch-desktop", .classes = "font-normal"}, "Desktop alert")))
                   ->data("slot", "checkbox-group")));
}
