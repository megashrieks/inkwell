#include "ui/components/label.h"
#include "ui/components/radio_group.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return RadioGroup({.default_value = "comfortable", .label = "Density"},
      div("flex items-center gap-3",
          RadioGroupItem({.value = "comfortable", .id = "rg-comfortable"}),
          Label({.for_id = "rg-comfortable"}, "Comfortable")),
      div("flex items-center gap-3",
          RadioGroupItem({.value = "compact", .id = "rg-compact"}),
          Label({.for_id = "rg-compact"}, "Compact")),
      div("flex items-center gap-3",
          RadioGroupItem({.value = "archive", .id = "rg-archive", .disabled = true}),
          Label({.for_id = "rg-archive"}, "Archive")));
}
