#include "ui/components/trace.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Trace({.classes = "max-w-sm"},
      TraceLine({}, TraceIcon({}, icon("", icons::Search)),
                TraceTitle({}, "Searched workspace for layout_pass")),
      TraceLine({}, TraceIcon({}, icon("", icons::FileText)),
                TraceTitle({}, "Read ui/style.h")),
      el(Tag::A, "block",
            TraceLine({}, TraceIcon({}, icon("", icons::Globe)),
                      TraceTitle({}, "Style engine reference"),
                      TraceIcon({}, icon("", icons::ArrowUpRight))))
          ->attr("href", "#"));
}
