#include "ui/components/field.h"
#include "ui/components/form.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return FieldGroup({.classes = "w-full"},
      Field({.orientation = FieldOrientation::Responsive},
            FieldContent({}, FieldLabel({.for_id = "profile-name"}, "Full name"),
                         FieldDescription({}, "Shown beside your comments.")),
            Input({.placeholder = "Ana Lin", .id = "profile-name"})),
      Field({.invalid = true}, FieldLabel({.for_id = "handle"}, "Handle"),
            Input({.id = "handle", .default_value = "ana lin", .invalid = true}),
            FieldError({}, "Spaces are not allowed.")),
      Field({.orientation = FieldOrientation::Horizontal, .disabled = true},
            Checkbox({.default_checked = true, .disabled = true, .id = "audit-lock"}),
            FieldLabel({.for_id = "audit-lock"}, "Keep audit log (locked by team)")));
}
