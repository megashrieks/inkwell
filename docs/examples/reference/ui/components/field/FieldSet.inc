#include "ui/components/field.h"
#include "ui/components/input.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return FieldSet({.classes = "w-full"}, FieldLegend({}, "Shipping address"),
      FieldDescription({}, "Where we deliver printed copies."),
      FieldGroup({},
          Field({}, FieldLabel({.for_id = "street"}, "Street"),
                Input({.placeholder = "214 Cedar St", .id = "street"})),
          div("grid grid-cols-2 gap-4",
                 Field({}, FieldLabel({.for_id = "city"}, "City"), Input({.placeholder = "Portland", .id = "city"})),
                 Field({}, FieldLabel({.for_id = "postal"}, "Postal code"),
                       Input({.placeholder = "97205", .id = "postal"})))));
}
