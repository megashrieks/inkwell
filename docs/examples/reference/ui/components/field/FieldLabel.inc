#include "ui/components/field.h"
#include "ui/components/form.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return FieldGroup({.classes = "w-full gap-4"},
      Field({}, FieldLabel(LabelProps{.for_id = "reply-email"}, "Reply-to address"),
            Input({.placeholder = "ana@example.com", .type = "email", .id = "reply-email"})),
      Field({.orientation = FieldOrientation::Horizontal}, Checkbox({.default_checked = true, .id = "weekly"}),
            FieldLabel(LabelProps{.for_id = "weekly", .classes = "font-normal"}, "Send a weekly summary")));
}
