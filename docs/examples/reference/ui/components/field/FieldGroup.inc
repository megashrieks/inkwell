#include "ui/components/field.h"
#include "ui/components/form.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return FieldGroup({.classes = "w-full"},
      Field({}, FieldLabel({.for_id = "folder-name"}, "Folder name"),
            Input({.placeholder = "Quarterly plans", .id = "folder-name"})),
      FieldSeparator({}),
      FieldSet({}, FieldLegend({.variant = FieldLegendVariant::Label}, "Alerts"),
               FieldGroup({},
                          Field({.orientation = FieldOrientation::Horizontal},
                                Checkbox({.default_checked = true, .id = "al-digest"}),
                                FieldLabel({.for_id = "al-digest", .classes = "font-normal"}, "Daily digest")),
                          Field({.orientation = FieldOrientation::Horizontal}, Checkbox({.id = "al-mentions"}),
                                FieldLabel({.for_id = "al-mentions", .classes = "font-normal"}, "Mentions")))
                   ->data("slot", "checkbox-group")));
}
