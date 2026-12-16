#include "ui/components/empty.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Empty({.classes = "border"},
               EmptyHeader({}, EmptyMedia({.variant = EmptyMediaVariant::Icon}, icon("", icons::Bookmark)),
                           EmptyTitle({}, "No saved pages"),
                           EmptyDescription({}, el(Tag::A, "", "Import bookmarks")->attr("href", "#import"),
                                            ", or save a page from the toolbar.")));
}
