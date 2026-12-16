#include "ui/components/trace.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return TraceLine({}, TraceIcon({}, icon("", icons::FileText)),
                   TraceTitle({}, "Opened docs/reference.md"),
                   TraceIcon({}, icon("", icons::ChevronRight)));
}
