#include "ui/components/trace.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Trace({.classes = "max-w-sm"},
               TraceLine({}, TraceIcon({}, icon("", icons::CircleCheck)),
                         TraceTitle({}, "Compiled 12 translation units")),
               TraceLine({.status = TraceStatus::Error}, TraceIcon({}, icon("", icons::CircleAlert)),
                         TraceTitle({}, "Link failed: missing symbol")),
               TraceLine({.status = TraceStatus::Running}, TraceIcon({}, icon("", icons::LoaderCircle)),
                         TraceTitle({}, "Running integration suite")),
               TraceLine({.status = TraceStatus::Pending}, TraceIcon({}, icon("", icons::Circle)),
                         TraceTitle({}, "Publish release archive")));
}
