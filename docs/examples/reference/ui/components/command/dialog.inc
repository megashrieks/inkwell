#include "ui/components/command.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

static constexpr CommandItem kActions[] = {
    {"New window", "General", "Ctrl+N"},
    {"Settings", "General", "Ctrl+,"},
    {"Show sidebar", "View", "Ctrl+B"},
    {"Full screen", "View", "F11"},
};

Node* example() {
  StateHandle<Str> last = use_state(Str("none yet"));
  return div("flex items-center gap-4",
                CommandDialog({.command = {.items = {kActions, IW_COUNT(kActions)},
                                               .placeholder = "Search actions",
                                               .on_select = [last](u32 i) { last.set(kActions[i].label); }},
                                   .trigger = "Find action",
                                   .title = "Actions"}),
                div("flex gap-1 text-sm",
                       txt("text-muted-foreground", "Last action:"),
                       txt("", last.get())));
}
