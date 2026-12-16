#include "ui/components/trace.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Trace({.classes = "max-w-sm"},
               TraceLine({}, TraceIcon({}, icon("", icons::FileText)),
                         TraceTitle({}, "Edited layout_grid.cpp"),
                         TraceDescription({.classes = "font-mono"}, "+48 -12")),
               TraceLine({}, TraceIcon({}, icon("", icons::Terminal)),
                         TraceTitle({}, "Ran unit tests"),
                         TraceDescription({}, "14s")),
               TraceLine({}, TraceIcon({}, icon("", icons::Search)),
                         TraceTitle({}, "Matched symbols"),
                         TraceDescription({}, "8 results")));
}
