#include "ui/components/empty.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Empty({.classes = "border"},
               EmptyHeader({}, EmptyMedia({.variant = EmptyMediaVariant::Icon}, icon("", icons::Search)),
                           EmptyTitle({}, "No matching notes"),
                           EmptyDescription({}, "No note holds the word archive. Try another word or clear the filter.")));
}
