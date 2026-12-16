#pragma once
// Dropdown Menu: the component guide's docs examples (dropdown-menu-demo, dropdown-menu-checkboxes,
// dropdown-menu-radio-group) on ui/components/menu.h, and a menu with icons and a destructive item.
#include "section.h"

namespace gallery {

// dropdown-menu-demo: an account menu with groups, shortcuts, a submenu and a disabled item.
inline Node* DropdownMenuAccount() {
  auto item = [&](Str label, Str shortcut = {}, bool disabled = false) {
    return DropdownMenuItem({.disabled = disabled}, label,
                            shortcut.len() ? DropdownMenuShortcut({}, shortcut) : nullptr);
  };
  return DropdownMenu({},
                      DropdownMenuTrigger({}, Button({.variant = ButtonVariant::Outline}, "Open")),
                      DropdownMenuContent({.classes = "w-56", .align = overlay::AnchoredAlign::Start},
                                          DropdownMenuLabel({}, "My Account"),
                                          DropdownMenuGroup({}, item("Profile", "Shift+Ctrl+P"), item("Billing", "Ctrl+B"),
                                                            item("Settings", "Ctrl+S"), item("Keyboard shortcuts", "Ctrl+K")),
                                          DropdownMenuSeparator({}),
                                          DropdownMenuGroup({}, item("Team"),
                                                            DropdownMenuSub({},
                                                                            DropdownMenuSubTrigger({}, "Invite users"),
                                                                            DropdownMenuSubContent({}, item("Email"),
                                                                                                   item("Message"),
                                                                                                   DropdownMenuSeparator({}),
                                                                                                   item("More..."))),
                                                            item("New Team", "Ctrl+T")),
                                          DropdownMenuSeparator({}), item("Repository"), item("Support"),
                                          item("API", {}, true),
                                          DropdownMenuSeparator({}), item("Log out", "Shift+Ctrl+Q")));
}

// dropdown-menu-checkboxes: the appearance toggles.
inline Node* DropdownMenuCheckboxes() {
  StateHandle<bool> status_bar = use_state(true), activity_bar = use_state(false), panel = use_state(false);
  return DropdownMenu({},
                      DropdownMenuTrigger({}, Button({.variant = ButtonVariant::Outline}, "Checkboxes")),
                      DropdownMenuContent({.classes = "w-56"}, DropdownMenuLabel({}, "Appearance"),
                                          DropdownMenuSeparator({}),
                                          DropdownMenuCheckboxItem({.checked = status_bar.get() && panel.get(),
                                                   .indeterminate = status_bar.get() != panel.get(),
                                                   .on_checked_change =
                                                       [status_bar, panel](bool v) { status_bar.set(v); panel.set(v); }},
                                              "All available regions"),
                                          DropdownMenuCheckboxItem({.checked = status_bar.get(),
                                                   .on_checked_change = [status_bar](bool v) { status_bar.set(v); }},
                                              "Status Bar"),
                                          DropdownMenuCheckboxItem({.checked = activity_bar.get(),
                                                   .disabled = true,
                                                   .on_checked_change = [activity_bar](bool v) { activity_bar.set(v); }},
                                              "Activity Bar"),
                                          DropdownMenuCheckboxItem({.checked = panel.get(),
                                                   .on_checked_change = [panel](bool v) { panel.set(v); }},
                                              "Panel")));
}

// dropdown-menu-radio-group: the panel's position.
inline Node* DropdownMenuRadios() {
  StateHandle<String> position = use_state(String("bottom"));
  return DropdownMenu({},
                      DropdownMenuTrigger({}, Button({.variant = ButtonVariant::Outline}, "Radio Group")),
                      DropdownMenuContent({.classes = "w-56"}, DropdownMenuLabel({}, "Panel Position"),
                                          DropdownMenuSeparator({}),
                                          DropdownMenuRadioGroup({.value = position.get().str(),
                                                                  .on_value_change = [position](Str v) { position.set(String(v)); }},
                                                                 DropdownMenuRadioItem({.value = "top"}, "Top"),
                                                                 DropdownMenuRadioItem({.value = "bottom"}, "Bottom"),
                                                                 DropdownMenuRadioItem({.value = "right"}, "Right"))));
}

// Icons, a submenu and a destructive item: a file's actions.
inline Node* DropdownMenuFileActions() {
  auto item = [&](IconId ic, Str label, Str shortcut = {}) {
    return DropdownMenuItem({}, icon("", ic), label,
                            shortcut.len() ? DropdownMenuShortcut({}, shortcut) : nullptr);
  };
  return DropdownMenu({.modal = false},
                      DropdownMenuTrigger({},
                                          Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Icon},
                                                 icon("", icons::Ellipsis))
                                              ->aria("label", "File actions")),
                      DropdownMenuContent({.classes = "w-48", .align = overlay::AnchoredAlign::End},
                                          item(icons::Pencil, "Rename", "F2"), item(icons::Copy, "Duplicate", "Ctrl+D"),
                                          DropdownMenuSub({},
                                                          DropdownMenuSubTrigger({}, icon("", icons::Share), "Share"),
                                                          DropdownMenuSubContent({}, item(icons::Mail, "Email"),
                                                                                 item(icons::MessageSquare, "Message"))),
                                          DropdownMenuSeparator({}),
                                          DropdownMenuItem({.destructive = true}, icon("", icons::Trash), "Delete",
                                                           DropdownMenuShortcut({}, "Del"))));
}

inline Node* DropdownMenuExamples() {
  return div("flex flex-wrap items-center gap-3", component(DropdownMenuAccount), component(DropdownMenuCheckboxes),
                component(DropdownMenuRadios), component(DropdownMenuFileActions));
}

}  // namespace gallery
