#pragma once
#include "example.h"
#include "ui/components/command.h"
#include "ui/components/popover.h"

namespace gallery {

namespace workspace_picker {
inline constexpr CommandItem items[] = {
    {"Personal notes"}, {.label = "Team archive", .disabled = true}, {"Team design"}, {"Team research"}};

struct Choice {
  int selected = -1;
  bool open = false;
  bool session = false;
  bool operator==(const Choice&) const = default;
};

inline Node* Options(const StateHandle<Choice>& choice) {
  return Command({.items = {items, IW_COUNT(items)}, .placeholder = "Filter workspaces",
                      .empty = "No matching workspaces.", .on_select = [choice](u32 i) {
                        auto value = choice.get();
                        if (!value.open) return;  // A dismissed editor may still receive input before the next frame.
                        value.selected = int(i);
                        value.open = false;
                        choice.set(value);
                      }, .selected = choice.get().selected});
}

inline Node* Picker() {
  auto choice = use_state(Choice{});
  auto value = choice.get();
  auto change = [choice](bool open) {
    auto next = choice.get();
    if (open && !next.open) next.session = !next.session;
    next.open = open;
    choice.set(next);
  };
  Node* editor = div("contents", component(Options, choice)->key(value.session));
  if (!value.open) editor->attr("inert", "");
  return Popover({.open = value.open, .on_open_change = change},
                 PopoverTrigger({},
                                Button({.variant = ButtonVariant::Outline},
                                       value.selected < 0 ? Str("Choose workspace") : items[value.selected].label)),
                 PopoverContent({.classes = "p-0", .align = overlay::AnchoredAlign::Start,
                                     .on_escape_key_down = [](Event& e) {
                                       auto* field = e.target ? e.target->text_field() : nullptr;
                                       if (field && field->ime.active) e.prevent_default();
                                     }},
                                editor));
}
}  // namespace workspace_picker

inline Node* ComboboxPage() {
  return page(section("Combobox",
                          "Open the workspace picker, type to filter, and use the arrow keys to browse. "
                          "Enter chooses a workspace; Escape leaves the current choice unchanged.",
                          example("Workspace", component(workspace_picker::Picker))));
}

}  // namespace gallery
