#include "ui/components/field.h"
#include "ui/components/input.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return FieldSet({.classes = "w-full"}, FieldLegend({}, "Export slug"),
      FieldDescription({}, "Used in the file name when you share a folder."),
      Field({}, FieldLabel({.for_id = "slug"}, "Slug"), Input({.placeholder = "field-notes", .id = "slug"}),
            FieldDescription({}, el(Tag::A, "", "Read the naming rules")->attr("href", "#rules"),
                             ", or leave blank to use the folder title.")));
}
