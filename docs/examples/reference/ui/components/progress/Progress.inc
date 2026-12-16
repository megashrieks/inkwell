#include "ui/components/progress.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto row = [&](Str label, Str status, ProgressProps props) {
    return div("flex flex-col gap-1.5",
        div("flex justify-between text-sm",
            txt("font-medium", label),
            txt("text-muted-foreground", status)),
        Progress(props));
  };
  return div("flex w-80 flex-col gap-4",
      row("Indexing workspace", "65%", {.value = 65}),
      row("Export complete", "100%", {.value = 60, .max = 60}),
      row("Waiting for server", "Unknown", {.indeterminate = true}));
}
