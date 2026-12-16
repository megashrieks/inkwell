#pragma once
#include "example.h"
#include "ui/components/command.h"

namespace gallery {

inline Node* CommandPage() {
  static constexpr CommandItem items[] = {
      {.label = "Open workspace", .group = "Workspace"},
      {.label = "Switch workspace", .group = "Workspace"},
      {.label = "Archive workspace", .group = "Workspace", .disabled = true},
      {.label = "New note", .group = "Notes"},
      {.label = "Open note", .group = "Notes"},
      {.label = "Find in notes", .group = "Notes"},
  };
  auto selected = use_state(Str("None"));
  CommandProps commands{.items = {items, IW_COUNT(items)},
                        .placeholder = "Search commands",
                        .empty = "No matching commands.",
                        .on_select = [selected](u32 index) { selected.set(items[index].label); }};
  Str last = selected.get();
  return page(section("Command", "Type to filter commands. Use the arrow keys to navigate and Enter to choose.",
      div(kExampleList,
             example("Inline palette",
                     div("w-full max-w-sm", Command(commands))->test_id("command-inline")),
             example("Dialog", CommandDialog(CommandDialogProps{.command = commands, .trigger = "Open commands",
                                                                        .title = "Workspace commands"})),
             el(Tag::P, "text-sm text-muted-foreground", fmt("Last command: %.*s", (int)last.len(), last.ptr))->aria("live", "polite"),
             example("Empty collection",
                     div("w-full max-w-sm",
                            Command(CommandProps{.placeholder = "Search recent commands", .empty = "No recent commands."}))
                         ->test_id("command-empty")))));
}

}  // namespace gallery
