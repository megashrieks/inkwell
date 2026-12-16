#include "ui/components/trace.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Trace({.classes = "max-w-sm"},
      TraceCollapsible({.default_open = true},
                       TraceCollapsibleTrigger({},
                                               TraceLine({}, TraceIcon({}, icon("", icons::Terminal)),
                                                         TraceTitle({}, "Ran build.bat tests"))),
                       TraceCollapsibleContent({},
                                               el(Tag::Pre, "rounded-md bg-muted p-3 text-xs", "42 passed, 0 failed (1.8s)"))),
      TraceCollapsible({},
                       TraceCollapsibleTrigger({},
                                               TraceLine({}, TraceIcon({}, icon("", icons::FileText)),
                                                         TraceTitle({}, "Inspected 3 log files"))),
                       TraceCollapsibleContent({}, "No warnings recorded.")));
}
