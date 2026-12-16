#pragma once
#include "example.h"
#include "ui/components/resizable.h"

namespace gallery {

inline Node* ResizableExamples() {
  auto pane = [&](Str text) {
    return div("flex size-full items-center justify-center bg-card text-sm font-medium", text);
  };
  ResizablePanel stack[] = {{"Summary", pane("Summary")}, {"Notes", pane("Notes")}};
  ResizablePanel columns[] = {{"Outline", pane("Outline")}, {"Workspace", pane("Workspace"), 2},
                              {"Inspector", ResizablePanelGroup({.orientation = Orientation::Vertical}, stack)}};
  return example("Workspace", ResizablePanelGroup({.classes = "h-52 w-full rounded-md border"}, columns)
                                      ->test_id("resizable-workspace"));
}

}  // namespace gallery
