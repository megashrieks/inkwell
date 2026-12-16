#pragma once
// Context Menu: the component guide's docs examples (context-menu-demo, -basic, -submenu,
// -checkboxes, -radio, -icons, -destructive, -sides, -groups, -shortcuts) on ui/components/menu.h.
// The trigger areas take the focus, so the Menu key and Shift+F10 open them too. Shortcuts are
// spelled out (Ctrl+R) where the reference shows the Command glyph; the people are made up.
#include "example.h"

namespace gallery {

constexpr Str kContextMenuArea =
    "flex aspect-video w-full max-w-xs items-center justify-center rounded-xl border border-dashed text-sm "
    "outline-none focus-visible:border-ring focus-visible:ring-[3px] focus-visible:ring-ring/50";

inline Node* context_menu_area(Str label) { return div(kContextMenuArea, label)->tab_index(0); }

inline Node* context_menu_item(Str label, Str shortcut = {}, bool disabled = false) {
  return ContextMenuItem({.disabled = disabled}, label,
                         shortcut.len() ? ContextMenuShortcut({}, shortcut) : nullptr);
}

inline Node* context_menu_more_tools(Str classes) {
  return ContextMenuSub({}, ContextMenuSubTrigger({}, "More Tools"),
                        ContextMenuSubContent({.classes = classes},
                                              ContextMenuGroup({}, context_menu_item("Save Page..."),
                                                               context_menu_item("Create Shortcut..."),
                                                               context_menu_item("Name Window...")),
                                              ContextMenuSeparator({}),
                                              ContextMenuGroup({}, context_menu_item("Developer Tools")),
                                              ContextMenuSeparator({}),
                                              ContextMenuGroup({}, ContextMenuItem({.destructive = true}, "Delete"))));
}

// context-menu-demo: navigation, a submenu, checkbox items and a radio group.
inline Node* ContextMenuDemo() {
  StateHandle<bool> bookmarks = use_state(true), urls = use_state(false);
  StateHandle<String> person = use_state(String("erin"));
  return ContextMenu({},
                     ContextMenuTrigger({}, context_menu_area("Right click here")->test_id("context-demo")),
                     ContextMenuContent({.classes = "w-48"},
                                        ContextMenuGroup({}, context_menu_item("Back", "Ctrl+["),
                                                         context_menu_item("Forward", "Ctrl+]", true),
                                                         context_menu_item("Reload", "Ctrl+R"),
                                                         context_menu_more_tools("w-44")),
                                        ContextMenuSeparator({}),
                                        ContextMenuGroup({},
                                            ContextMenuCheckboxItem({.checked = bookmarks.get(), .on_checked_change = [bookmarks](bool v) { bookmarks.set(v); }},
                                                                    "Show Bookmarks"),
                                            ContextMenuCheckboxItem({.checked = urls.get(),
                                                                     .on_checked_change = [urls](bool v) { urls.set(v); }},
                                                                    "Show Full URLs")),
                                        ContextMenuSeparator({}),
                                        ContextMenuGroup({},
                                                         ContextMenuRadioGroup({.value = person.get().str(),
                                                                                .on_value_change = [person](Str v) { person.set(String(v)); }},
                                                                               ContextMenuLabel({}, "People"),
                                                                               ContextMenuRadioItem({.value = "erin"},
                                                                                                    "Erin Finch"),
                                                                               ContextMenuRadioItem({.value = "noah"},
                                                                                                    "Noah Park")))));
}

// context-menu-basic: three items, one disabled.
inline Node* ContextMenuBasic() {
  return ContextMenu({},
                     ContextMenuTrigger({}, context_menu_area("Right click here")),
                     ContextMenuContent({},
                                        ContextMenuGroup({}, context_menu_item("Back"),
                                                         context_menu_item("Forward", {}, true),
                                                         context_menu_item("Reload"))));
}

// context-menu-submenu: a submenu after the clipboard items.
inline Node* ContextMenuSubmenu() {
  return ContextMenu({},
                     ContextMenuTrigger({}, context_menu_area("Right click here")),
                     ContextMenuContent({},
                                        ContextMenuGroup({}, context_menu_item("Copy", "Ctrl+C"),
                                                         context_menu_item("Cut", "Ctrl+X")),
                                        context_menu_more_tools({})));
}

// context-menu-checkboxes: the browser's view toggles.
inline Node* ContextMenuCheckboxes() {
  StateHandle<bool> bar = use_state(true), urls = use_state(false), tools = use_state(true);
  auto check = [&](StateHandle<bool> h, Str label) {
    return ContextMenuCheckboxItem({.checked = h.get(), .on_checked_change = [h](bool v) { h.set(v); }},
                                   label);
  };
  return ContextMenu({},
                     ContextMenuTrigger({}, context_menu_area("Right click here")),
                     ContextMenuContent({},
                                        ContextMenuGroup({}, check(bar, "Show Bookmarks Bar"), check(urls, "Show Full URLs"),
                                                         check(tools, "Show Developer Tools"))));
}

// context-menu-radio: two radio groups under labels.
inline Node* ContextMenuRadio() {
  StateHandle<String> user = use_state(String("erin")), theme = use_state(String("light"));
  auto radio = [&](Str value, Str label) { return ContextMenuRadioItem({.value = value}, label); };
  return ContextMenu({}, ContextMenuTrigger({}, context_menu_area("Right click here")),
      ContextMenuContent({},
                         ContextMenuGroup({}, ContextMenuLabel({}, "People"),
                                          ContextMenuRadioGroup({.value = user.get().str(),
                                                                 .on_value_change = [user](Str v) { user.set(String(v)); }},
                                                                radio("erin", "Erin Finch"), radio("noah", "Noah Park"))),
                         ContextMenuSeparator({}),
                         ContextMenuGroup({}, ContextMenuLabel({}, "Theme"),
                                          ContextMenuRadioGroup({.value = theme.get().str(),
                                                                 .on_value_change = [theme](Str v) { theme.set(String(v)); }},
                                                                radio("light", "Light"), radio("dark", "Dark"),
                                                                radio("system", "System")))));
}

inline Node* context_menu_icon_item(IconId ic, Str label, bool destructive = false) {
  return ContextMenuItem({.destructive = destructive}, icon("", ic), label);
}

// context-menu-icons: the clipboard with icons.
inline Node* ContextMenuIcons() {
  return ContextMenu({},
                     ContextMenuTrigger({}, context_menu_area("Right click here")),
                     ContextMenuContent({},
                                        ContextMenuGroup({}, context_menu_icon_item(icons::Copy, "Copy"),
                                                         context_menu_icon_item(icons::Scissors, "Cut"),
                                                         context_menu_icon_item(icons::ClipboardPaste, "Paste")),
                                        ContextMenuSeparator({}), ContextMenuGroup({}, context_menu_icon_item(icons::Trash, "Delete", true))));
}

// context-menu-destructive: a destructive item after the others.
inline Node* ContextMenuDestructive() {
  return ContextMenu({},
                     ContextMenuTrigger({}, context_menu_area("Right click here")),
                     ContextMenuContent({},
                                        ContextMenuGroup({}, context_menu_icon_item(icons::Pencil, "Edit"),
                                                         context_menu_icon_item(icons::Share, "Share")),
                                        ContextMenuSeparator({}), ContextMenuGroup({}, context_menu_icon_item(icons::Trash, "Delete", true))));
}

// context-menu-sides: the content on each side of the pointer.
inline Node* ContextMenuSides() {
  auto at = [&](Side side, Str label) {
    return ContextMenu({}, ContextMenuTrigger({}, context_menu_area(label)),
                       ContextMenuContent({.side = side},
                                          ContextMenuGroup({}, context_menu_item("Back"),
                                                           context_menu_item("Forward"),
                                                           context_menu_item("Reload"))));
  };
  return div("grid w-full max-w-sm grid-cols-2 gap-4", at(SideTop, "Right click (top)"), at(SideRight, "Right click (right)"),
                at(SideBottom, "Right click (bottom)"), at(SideLeft, "Right click (left)"));
}

// context-menu-groups: labelled groups of editing commands.
inline Node* ContextMenuGroups() {
  return ContextMenu({},
                     ContextMenuTrigger({}, context_menu_area("Right click here")),
                     ContextMenuContent({},
                                        ContextMenuGroup({}, ContextMenuLabel({}, "File"),
                                                         context_menu_item("New File", "Ctrl+N"),
                                                         context_menu_item("Open File", "Ctrl+O"),
                                                         context_menu_item("Save", "Ctrl+S")),
                                        ContextMenuSeparator({}),
                                        ContextMenuGroup({}, ContextMenuLabel({}, "Edit"),
                                                         context_menu_item("Undo", "Ctrl+Z"),
                                                         context_menu_item("Redo", "Shift+Ctrl+Z")),
                                        ContextMenuSeparator({}),
                                        ContextMenuGroup({}, context_menu_item("Cut", "Ctrl+X"),
                                                         context_menu_item("Copy", "Ctrl+C"),
                                                         context_menu_item("Paste", "Ctrl+V")),
                                        ContextMenuSeparator({}),
                                        ContextMenuGroup({},
                                                         ContextMenuItem({.destructive = true}, "Delete",
                                                                         ContextMenuShortcut({}, "Del")))));
}

// context-menu-shortcuts: items with their shortcuts.
inline Node* ContextMenuShortcuts() {
  return ContextMenu({},
                     ContextMenuTrigger({}, context_menu_area("Right click here")),
                     ContextMenuContent({},
                                        ContextMenuGroup({}, context_menu_item("Back", "Ctrl+["),
                                                         context_menu_item("Forward", "Ctrl+]", true),
                                                         context_menu_item("Reload", "Ctrl+R")),
                                        ContextMenuSeparator({}),
                                        ContextMenuGroup({}, context_menu_item("Save", "Ctrl+S"),
                                                         context_menu_item("Save As...", "Shift+Ctrl+S"))));
}

inline Node* ContextMenuExamples() {
  return div("grid w-full max-w-3xl grid-cols-2 gap-x-6 gap-y-10", example("Demo", component(ContextMenuDemo)),
                example("Basic", component(ContextMenuBasic)), example("Submenu", component(ContextMenuSubmenu)),
                example("Checkboxes", component(ContextMenuCheckboxes)), example("Radio", component(ContextMenuRadio)),
                example("Icons", component(ContextMenuIcons)), example("Destructive", component(ContextMenuDestructive)),
                example("Groups", component(ContextMenuGroups)), example("Shortcuts", component(ContextMenuShortcuts)),
                example("Sides", component(ContextMenuSides)));
}

}  // namespace gallery
