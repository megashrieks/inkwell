#include "ui/components/trace.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Trace({.classes = "max-w-sm"},
      TraceCollapsible({},
                       TraceCollapsibleTrigger({},
                                               TraceLine({}, TraceIcon({}, icon("", icons::Terminal)),
                                                         TraceTitle({}, "Show compiler diagnostics"))),
                       TraceCollapsibleContent({}, "0 errors, 0 warnings")),
      TraceCollapsible({},
                       TraceCollapsibleTrigger({},
                                               TraceLine({.status = TraceStatus::Error},
                                                         TraceIcon({}, icon("", icons::CircleAlert)),
                                                         TraceTitle({}, "Failed to verify checksums"))),
                       TraceCollapsibleContent({}, "SHA-256 mismatch in archive.zip")));
}
