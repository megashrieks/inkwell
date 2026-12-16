#include "ui/components/command.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

static constexpr CommandItem kActions[] = {
    {"Open file", "Files", "Ctrl+O"},
    {"Save", "Files", "Ctrl+S"},
    {.label = "Archive", .group = "Files", .disabled = true},
    {"Zoom in", "View", "Ctrl+="},
    {"Zoom out", "View", "Ctrl+-"},
};

Node* example() {
  StateHandle<Str> last = use_state(Str("none yet"));
  return div("flex w-72 flex-col gap-2",
                Command({.items = {kActions, IW_COUNT(kActions)},
                             .placeholder = "Search actions",
                             .empty = "No matching actions",
                             .on_select = [last](u32 i) { last.set(kActions[i].label); }}),
                div("flex gap-1 text-sm",
                       txt("text-muted-foreground", "Last action:"),
                       txt("", last.get())));
}
