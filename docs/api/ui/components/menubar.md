# `ui/components/menubar.h`

Horizontal application menu bar combining one roving-focus group (`ui/components/roving_focus.h`) with one non-modal menu level (`ui/components/menu.h`) per trigger. Only one menu in a bar can be open at a time.

Users enter the bar with Tab, F10, or a bare Alt release (cancelled if another key or pointer press intervenes). Left and Right arrows move focus across triggers (wrapping when `loop` is `true`), Down, Enter, or Space opens a menu, and while any menu is open, hovering another trigger or pressing Left/Right switches straight to the adjacent menu (submenu arrow keys take precedence when inside a submenu). Pressing and dragging from a trigger into its menu lets pointer release activate an item directly. Debug builds panic if a menubar part is rendered outside `Menubar` or if `MenubarTrigger` or `MenubarContent` is rendered outside `MenubarMenu`. Call every menubar component directly with its props and children. The examples below use `div`, `use_state`, `Event::prevent_default`, `String`, `Str`, `MenuTriggerProps`, `MenuLabelProps`, `MenuPartProps`, `MenuItemProps`, `MenuCheckboxItemProps`, `MenuSubProps`, `MenuSubTriggerProps`, `MenuSubContentProps`, `MenuRadioGroupProps`, `MenuRadioItemProps`, and `MenuContentCallbacks` from `ui/components/menu.h`.

```cpp
struct MenubarProps {
  Str classes;
  Str default_value;
  overlay::Controlled<Str> value;
  bool loop = true;
  Fn<void(Str)> on_value_change;  // valid during the call only: copy it to keep it, e.g. [s](Str v) { s.set(String(v)); }
  void own();  // component() calls it: copies a String value (overlay::Controlled)
};
```

Root configuration for `Menubar`:

- `classes`: utility classes merged after `kMenubar` (`flex h-9 items-center gap-1 rounded-md border bg-background p-1 shadow-xs`).
- `default_value`: value of the menu opened initially when uncontrolled; empty starts with all menus closed.
- `value`: `overlay::Controlled<Str>` (unset by default). Leave unset for uncontrolled state; assign a string (including `""` to close all menus) so `Menubar` reads `value` directly and requests changes only through `on_value_change` without mutating internal state.
- `loop`: wraps Left/Right roving focus and open-menu switching between the first and last trigger (`true` by default).
- `on_value_change`: called with the newly opened menu's `Str` value or an empty `Str` on close. The argument is a borrowed view valid only during the callback; copy it into a `String` (for example `[s](Str v) { s.set(String(v)); }`) if you keep it.

```cpp
struct MenubarMenuProps {
  Str value;
};
```

Props for `MenubarMenu`:

- `value`: string identifier matching `MenubarProps::default_value`, `MenubarProps::value`, and `on_value_change`. When left empty, `MenubarMenu` assigns its generated trigger ID as the menu's value so each menu remains distinct.

```cpp
struct MenubarContentProps {
  Str classes;
  Side side = SideBottom;
  overlay::AnchoredAlign align = overlay::AnchoredAlign::Start;
  f32 side_offset = 8, align_offset = -4;
  bool avoid_collisions = true;
  overlay::Insets collision_padding;
  bool sticky_always = false, hide_when_detached = false, loop = false;
  MenuContentCallbacks on;
};
```

Positioning, loop, and callback configuration for `MenubarContent`:

- `classes`: utility classes merged after `kMenubarContent` (`min-w-[12rem]`, 192 px minimum width, `rounded-md border bg-popover p-1 text-popover-foreground shadow-md`, with open zoom, fade, and directional slide animations via `data-[state=open]:animate-in` plus `data-[state=closed]:fade-out-0` and `data-[state=closed]:zoom-out-95`; unlike `kMenubarSubContent`, `kMenubarContent` omits `data-[state=closed]:animate-out`, so it unmounts immediately on close unless the caller adds an exit animation in `classes`).
- `side`: preferred placement side relative to the trigger (`SideBottom` by default).
- `align`: cross-axis alignment against the trigger (`overlay::AnchoredAlign::Start` by default).
- `side_offset`: gap in pixels between trigger and content (`8` by default).
- `align_offset`: cross-axis nudge in pixels (`-4` by default, aligning the popover's inner padding with the trigger).
- `avoid_collisions`: flips or shifts inside the viewport near edges (`true` by default).
- `collision_padding`: `overlay::Insets` keeping the menu clear of viewport edges.
- `sticky_always`: keeps the menu clamped even if the trigger scrolls away (`false` by default).
- `hide_when_detached`: sets `data-hidden` when the trigger is clipped out of view (`false` by default).
- `loop`: wraps Up/Down arrow navigation inside the menu (`false` by default).
- `on`: `MenuContentCallbacks` from `ui/components/menu.h` for Escape, outside interaction, and close focus restoration. When switching directly to another menu in the same bar, `MenubarContent` automatically prevents `on_close_auto_focus` and outside-dismissal on the clicked trigger so focus moves cleanly to the next menu.

```cpp
template<typename... C> LibraryNode<detail::Menubar> Menubar(const MenubarProps& p, C&&... children);
```

Root component emitting `<div role="menubar" aria-orientation="horizontal" data-slot="menubar">`. Installs document-level keyboard listeners for F10, bare Alt release, and open-menu Left/Right switching, manages controlled or uncontrolled active menu state, and wraps its children in a horizontal roving-focus group.

```cpp
template<typename... C> LibraryNode<detail::MenubarMenu> MenubarMenu(const MenubarMenuProps& p, C&&... children);
```

Per-menu provider inside `Menubar` connecting one `MenubarTrigger` and one `MenubarContent`. Derives its open state from comparing `MenubarMenuProps::value` (or its generated ID) against the enclosing `Menubar`'s active value and provides a non-modal `MenuContext` styled with `kMenubarStyle`.

```cpp
template<typename... C> LibraryNode<detail::MenubarTrigger> MenubarTrigger(const MenuTriggerProps& p, C&&... children);
```

Top-level trigger inside `MenubarMenu` (`role="menuitem"`, `aria-haspopup="menu"`, `aria-expanded`, `aria-controls` when open, `data-state="open"|"closed"`, `data-slot="menubar-trigger"`). Clones a single element child (`asChild`) or renders a fallback `<button type="button">` styled with `kMenubarTrigger`. Toggles on primary press, supports press-drag-release into items, switches immediately on pointer hover while another menu in the bar is open, and opens on Enter, Space, or Down arrow.

```cpp
template<typename... C> LibraryNode<detail::MenubarContent> MenubarContent(const MenubarContentProps& p, C&&... children);
```

Anchored top-layer menu surface (`role="menu"`, `aria-orientation="vertical"`, `data-slot="menubar-content"`, portaled inside `menubar-portal`) for a `MenubarMenu`. Unmounts immediately on close because `kMenubarContent` omits `data-[state=closed]:animate-out` (unless the caller adds an exit animation in `classes`), restores focus to its trigger when closed without switching to a sibling menu, and supports Up/Down/Home/End navigation and type-ahead search.

```cpp
template<typename... C> Node* MenubarLabel(const MenuLabelProps& p, C&&... children);
```

Plain builder (call directly without `component`) emitting a section heading `<div>` with `data-slot="menubar-label"`, `px-2 py-1.5 text-sm font-medium`, and optional `data-inset="true"` (`ps-8`) when `MenuLabelProps::inset` is `true`.

```cpp
template<typename... C> Node* MenubarGroup(const MenuPartProps& p, C&&... children);
```

Plain builder (call directly without `component`) wrapping related menubar items inside `<div role="group" data-slot="menubar-group">` with optional `MenuPartProps::classes`. Conveys logical section structure to assistive technology without adding visual chrome.

```cpp
template<typename... C> LibraryNode<detail::MenubarItem> MenubarItem(const MenuItemProps& p, C&&... children);
```

Menubar alias forwarding directly to `MenuItem` (`ui/components/menu.h`) with `data-slot="menubar-item"` and dropdown-menu item styling. Supports icons, `inset`, `disabled`, `destructive`, and `on_select` (call `e.prevent_default()` to keep the menu open).

```cpp
template<typename... C> Node* MenubarShortcut(const MenuPartProps& p, C&&... children);
```

Plain builder (call directly without `component`) emitting `<span data-slot="menubar-shortcut">` styled with `ms-auto text-xs tracking-widest text-muted-foreground`. Place it after the label inside a `MenubarItem` as a visual keyboard hint; it does not bind hotkeys.

```cpp
inline Node* MenubarSeparator(const MenuPartProps& p);
```

Plain builder (call directly without `component`) emitting `<div role="separator" aria-orientation="horizontal" data-slot="menubar-separator">` styled with `bg-border -mx-1 my-1 h-px`, stretching across the menu's horizontal padding to divide groups of actions cleanly.

```cpp
template<typename... C> LibraryNode<detail::MenubarCheckboxItem> MenubarCheckboxItem(const MenuCheckboxItemProps& p, C&&... children);
```

Menubar alias forwarding directly to `MenuCheckboxItem` (`ui/components/menu.h`) with `data-slot="menubar-checkbox-item"` and `kMenubarCheckboxItem` (`rounded-xs`, `ps-8`). Displays a check icon for `checked`, a minus icon for `indeterminate`, and updates via `on_checked_change`.

Example (`view.inc`):

```cpp
#include "ui/components/menubar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto notes = use_state(true);
  return div("pt-4 pl-6",
      Menubar({},
          MenubarMenu({.value = "file"},
              MenubarTrigger({}, "File"),
              MenubarContent({},
                  MenubarItem({}, "New tab", MenubarShortcut({}, "Ctrl+T")),
                  MenubarItem({}, "Print", MenubarShortcut({}, "Ctrl+P")))),
          MenubarMenu({.value = "view"},
              MenubarTrigger({}, "View"),
              MenubarContent({},
                  MenubarLabel({}, "Reading"),
                  MenubarGroup({},
                      MenubarItem({}, "Zoom in", MenubarShortcut({}, "Ctrl++")),
                      MenubarItem({}, "Zoom out", MenubarShortcut({}, "Ctrl+-"))),
                  MenubarSeparator({}),
                  MenubarCheckboxItem({
                          .checked = notes.get(),
                          .on_checked_change = [notes](bool v) { notes.set(v); },
                          .on_select = [](Event& e) { e.prevent_default(); }},
                      "Show notes")))));
}
```

Builds a two-menu `Menubar` (`File` and `View`) and opens `View` to show `MenubarLabel`, `MenubarGroup`, `MenubarItem` with `MenubarShortcut`, `MenubarSeparator`, and a stateful `MenubarCheckboxItem` (`Show notes`) that keeps the menu open with `e.prevent_default()`.

```cpp
template<typename... C> LibraryNode<detail::MenubarSub> MenubarSub(const MenuSubProps& p, C&&... children);
```

Menubar alias forwarding directly to `MenuSub` (`ui/components/menu.h`). Connects a `MenubarSubTrigger` and `MenubarSubContent` inside a `MenubarContent` and closes automatically whenever its parent menu closes or switches.

```cpp
template<typename... C> LibraryNode<detail::MenubarSubTrigger> MenubarSubTrigger(const MenuSubTriggerProps& p, C&&... children);
```

Menubar alias forwarding directly to `MenuSubTrigger` (`ui/components/menu.h`) with `data-slot="menubar-sub-trigger"` and an automatic trailing `ChevronRight` icon (`rtl:rotate-180`). Opens on 100 ms hover, click, Enter, Space, or ArrowRight (ArrowLeft in RTL) before the bar's Left/Right menu switching runs.

```cpp
template<typename... C> LibraryNode<detail::MenubarSubContent> MenubarSubContent(const MenuSubContentProps& p, C&&... children);
```

Menubar alias forwarding directly to `MenuSubContent` (`ui/components/menu.h`) with `data-slot="menubar-sub-content"` and `kMenubarSubContent` (`min-w-[8rem]`, `shadow-lg`). Anchors beside its trigger (`SideRight` in LTR, `SideLeft` in RTL); ArrowLeft (ArrowRight in RTL) closes back to the sub-trigger instead of switching top-level menus.

```cpp
template<typename... C> LibraryNode<detail::MenubarRadioGroup> MenubarRadioGroup(const MenuRadioGroupProps& p, C&&... children);
```

Menubar alias forwarding directly to `MenuRadioGroup` (`ui/components/menu.h`) with `role="group"` and `data-slot="menubar-radio-group"`. Provides the selected `value` and `on_value_change` callback to descendant `MenubarRadioItem` entries inside the menu.

```cpp
template<typename... C> LibraryNode<detail::MenubarRadioItem> MenubarRadioItem(const MenuRadioItemProps& p, C&&... children);
```

Menubar alias forwarding directly to `MenuRadioItem` (`ui/components/menu.h`) with `data-slot="menubar-radio-item"` and `kMenubarCheckboxItem` styling. Shows an 8 px dot indicator and `aria-checked="true"` when its `value` matches the enclosing `MenubarRadioGroup`.

Example (`density.inc`):

```cpp
#include "ui/components/menubar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto density = use_state(String("wide"));
  return div("pt-4 pl-6",
      Menubar({.default_value = "view"},
          MenubarMenu({.value = "file"},
              MenubarTrigger({}, "File"),
              MenubarContent({},
                  MenubarItem({}, "Save"))),
          MenubarMenu({.value = "view"},
              MenubarTrigger({}, "View"),
              MenubarContent({},
                  MenubarItem({}, "Sidebar"),
                  MenubarSub({},
                      MenubarSubTrigger({}, "Density"),
                      MenubarSubContent({},
                          MenubarRadioGroup({
                                  .value = density.get().str(),
                                  .on_value_change = [density](Str v) { density.set(String(v)); }},
                              MenubarRadioItem({.value = "wide"}, "Wide"),
                              MenubarRadioItem({.value = "comfortable"}, "Comfortable"),
                              MenubarRadioItem({.value = "tight"}, "Tight"))))))));
}
```

Starts with `View` open via `MenubarProps::default_value = "view"` and opens a `MenubarSub` (`Density`) containing a `MenubarRadioGroup` (`Wide`, `Comfortable`, `Tight`) backed by `String` state whose `on_value_change` copies the borrowed `Str`.
