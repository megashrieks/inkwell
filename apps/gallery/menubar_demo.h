#pragma once
#include "section.h"

namespace gallery {

inline Node* MenubarExample() {
  auto item = [&](Str label, Str shortcut = {}) {
    return MenubarItem({}, label, shortcut.len() ? MenubarShortcut({}, shortcut) : nullptr);
  };
  auto menu = [&](Str label, auto... entries) {
    return MenubarMenu({.value = label}, MenubarTrigger({}, label),
                       MenubarContent({}, entries...));
  };
  auto bookmarks = use_state(true);
  auto profile = use_state(Str("Personal"));
  return Menubar({.classes = "w-fit"},
      menu("File", item("New Tab", "Ctrl+T"), item("New Window", "Ctrl+N"),
           MenubarItem({.disabled = true}, "New Private Window"), MenubarSeparator({}),
           MenubarSub({}, MenubarSubTrigger({}, "Share"),
                      MenubarSubContent({}, item("Email Link"), item("Copy Link"))),
           MenubarSeparator({}), item("Print", "Ctrl+P")),
      menu("Edit", item("Undo", "Ctrl+Z"), item("Redo", "Ctrl+Y"), MenubarSeparator({}),
           item("Cut"), item("Copy"), item("Paste")),
      menu("View", MenubarCheckboxItem({.checked = bookmarks.get(),
          .on_checked_change = [bookmarks](bool next) { bookmarks.set(next); }}, "Show Bookmarks"),
          MenubarSeparator({}), item("Reload")),
      menu("Profiles", MenubarRadioGroup({.value = profile.get(),
          .on_value_change = [profile](Str v) { profile.set(v == "Personal" ? Str("Personal") : Str("Work")); }},
          MenubarRadioItem({.value = "Personal"}, "Personal"),
          MenubarRadioItem({.value = "Work"}, "Work"))));
}

}  // namespace gallery
