#include "ui/components/resizable.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto pane = [&](Str title, Str detail) {
    return div("flex size-full flex-col justify-center gap-1 bg-card p-4",
        txt("text-sm font-medium text-card-foreground", title),
        txt("text-xs text-muted-foreground", detail));
  };
  ResizablePanel right[] = {
      {"Preview", pane("Preview", "Live canvas"), 3},
      {"Output", pane("Output", "0 errors"), 2},
  };
  ResizablePanel outer[] = {
      {"Editor", pane("Editor", "src/main.cpp"), 2},
      {"Inspector", ResizablePanelGroup({.orientation = Orientation::Vertical}, right), 1},
  };
  return ResizablePanelGroup({.classes = "h-44 w-96 overflow-hidden rounded-lg border border-border"}, outer);
}
