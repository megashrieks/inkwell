#include "ui/components/empty.h"
#include "ui/components/button.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Empty({.classes = "border border-dashed"},
      EmptyHeader({}, EmptyMedia({.variant = EmptyMediaVariant::Icon}, icon("", icons::Folder)),
                  EmptyTitle({}, "No folders yet"),
                  EmptyDescription({}, "Create a folder to group related notes, or bring one in from another device.")),
      EmptyContent({},
                   div("flex gap-2", Button({}, "New folder"),
                          Button({.variant = ButtonVariant::Outline}, "Import"))));
}
