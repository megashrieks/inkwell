#include "ui/components/trace.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return TraceCollapsible({.default_open = true},
      TraceCollapsibleTrigger({},
                              TraceLine({}, TraceIcon({}, icon("", icons::GitBranch)),
                                        TraceTitle({}, "Committed build configuration"))),
      TraceCollapsibleContent({},
          Trace({},
                TraceLine({}, TraceTitle({}, "Added config.toml"), TraceDescription({.classes = "font-mono"}, "+18")),
                TraceLine({}, TraceTitle({}, "Updated build.bat"), TraceDescription({.classes = "font-mono"}, "+4 -2")))));
}
