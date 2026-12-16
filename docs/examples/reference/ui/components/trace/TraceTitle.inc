#include "ui/components/trace.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Trace({.classes = "max-w-sm"},
               TraceLine({}, TraceIcon({}, icon("", icons::FileText)),
                         TraceTitle({}, "Parsed consumer-api.json"),
                         TraceDescription({}, "112 headers")),
               TraceLine({}, TraceIcon({}, icon("", icons::CircleCheck)),
                         TraceTitle({.classes = "font-medium text-foreground"}, "Generated API reference"),
                         TraceDescription({}, "0.4s")));
}
