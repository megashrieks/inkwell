#include "ui/components/field.h"
#include "ui/components/form.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Field({.orientation = FieldOrientation::Horizontal}, Checkbox({.default_checked = true, .id = "sync-notes"}),
      FieldContent({}, FieldLabel({.for_id = "sync-notes"}, "Sync notes across devices"),
                   FieldDescription({}, "Keep a copy of every folder on your phone and laptop.")));
}
