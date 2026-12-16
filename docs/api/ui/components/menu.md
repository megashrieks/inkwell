# `ui/components/menu.h`

Popover menus anchored to a trigger button (`DropdownMenu`) or opened at the pointer on a context-menu action (`ContextMenu`). Both families share the same item, checkbox, radio, and submenu components (`MenuItem`, `MenuCheckboxItem`, `MenuRadioGroup`, `MenuRadioItem`, `MenuSub`, `MenuSubTrigger`, `MenuSubContent`), which read their visual styling and `data-slot` names from the enclosing menu context and fall back to the dropdown-menu style when rendered outside a menu root.

Every menu surface portals into the document top layer, traps or tracks focus through `ui/overlay.h`, supports arrow-key navigation, Home/End jumps, type-ahead character search (resetting after 1 second of idle typing), pointer-hover highlight, press-drag-release selection from a dropdown trigger, and a 300 ms safe-triangle grace area when moving the pointer from a submenu trigger into its submenu content. Call every menu component directly with its props and children. The examples below use `div`, `icon`, `use_state`, `Button` (`ButtonProps`, `ButtonVariant::Outline` from `ui/components/button.h`), `icons::Copy`, `icons::Download`, `icons::FolderOpen`, `icons::Link`, `icons::Mail`, `icons::Share`, `icons::Trash` (`ui/icons.h`), `overlay::AnchoredAlign`, `overlay::Controlled`, `overlay::Insets`, `Side`, `Event::prevent_default`, `String`, `Str`, and `log_info`.

```cpp
struct DropdownMenuProps {
  overlay::Controlled<bool> open;
  bool default_open = false;
  Fn<void(bool open)> on_open_change;
  bool modal = true;
};
```

Root configuration for `DropdownMenu`:

- `open`: optional `overlay::Controlled<bool>` for controlled open state; leave unset for uncontrolled state.
- `default_open`: initial open state when uncontrolled (`false`).
- `on_open_change`: called with the next boolean state whenever the menu opens or closes.
- `modal`: when `true` (default), traps focus inside the menu content, marks the rest of the document inert while open, and suppresses focus-outside dismissal; set `false` for a non-modal menu that lets outside clicks pass through and dismiss on focus loss.

```cpp
struct MenuTriggerProps {
  Str classes;
  bool disabled = false;
};
```

Props for `DropdownMenuTrigger`:

- `classes`: utility classes merged onto the fallback `<button>` when the trigger does not wrap a single element child. When you pass one element child such as `Button`, the trigger clones that child (`asChild`) and preserves its own classes and `data-slot`.
- `disabled`: when `true`, disables the trigger button (`disabled`, `data-disabled=""`), blocks pointer and keyboard opening, and leaves the menu closed.

Example (`type_DropdownMenuProps.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex justify-center pt-4",
      DropdownMenu({},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Actions")),
          DropdownMenuContent({},
              DropdownMenuItem({.on_select = [](Event&) { log_info("Saved"); }}, "Save"),
              DropdownMenuItem({}, "Duplicate"),
              DropdownMenuSeparator({}),
              DropdownMenuItem({.destructive = true}, "Delete"))));
}
```

Builds a default `DropdownMenu` with an outline `Button` inside `DropdownMenuTrigger` and a `DropdownMenuContent` containing `Save`, `Duplicate`, a `DropdownMenuSeparator`, and a destructive `Delete` item. Choosing `Save` logs through `on_select` and closes the menu automatically.

```cpp
struct MenuContentCallbacks {
  Fn<void(Event&)> on_close_auto_focus;
  Fn<void(Event&)> on_escape_key_down;
  Fn<void(Event&)> on_pointer_down_outside;
  Fn<void(Event&)> on_focus_outside;
  Fn<void(Event&)> on_interact_outside;
};
```

Dismissal and focus callbacks carried by `MenuContentProps`, `ContextMenuContentProps`, and `MenuSubContentProps` in their `on` field:

- `on_close_auto_focus`: called before a root menu restores focus on close (to its trigger for `DropdownMenuContent`, or to the previously focused element for `ContextMenuContent`); call `e.prevent_default()` to keep focus elsewhere. Never called for `MenuSubContent`. When a non-modal menu or secondary press dismisses via outside interaction, `on_close_auto_focus` still fires, and automatic focus return is prevented afterward via `e.prevent_default()`.
- `on_escape_key_down`: called when Escape is pressed inside the menu; `e.prevent_default()` stops Escape from closing the menu tree.
- `on_pointer_down_outside`: called when a pointer press lands outside the menu layer; `e.prevent_default()` cancels dismissal.
- `on_focus_outside`: called when focus moves outside the menu layer. Modal menus automatically prevent default here; non-modal submenus close unless prevented or focused back on their trigger.
- `on_interact_outside`: called for either pointer-down or focus outside; `e.prevent_default()` cancels dismissal.

Example (`type_MenuContentCallbacks.inc`):

```cpp
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example(const MenuContentCallbacks& value) { return value.on_close_auto_focus; }
```

Reads the `on_close_auto_focus` callback member from a `MenuContentCallbacks` struct without mounting UI. Pass a `MenuContentCallbacks` instance inside `MenuContentProps::on`, `ContextMenuContentProps::on`, or `MenuSubContentProps::on` to intercept Escape, outside interactions, or focus restoration on close.

```cpp
struct MenuContentProps {
  Str classes;
  Side side = SideBottom;
  overlay::AnchoredAlign align = overlay::AnchoredAlign::Center;
  f32 side_offset = 4;
  f32 align_offset = 0;
  bool avoid_collisions = true;
  overlay::Insets collision_padding;
  bool sticky_always = false;
  bool hide_when_detached = false;
  bool loop = false;
  MenuContentCallbacks on;
};
```

Positioning, keyboard-loop, and callback configuration for `DropdownMenuContent`:

- `classes`: utility classes merged after the default popover surface (`min-w-[8rem]`, `rounded-md`, `border`, `bg-popover`, `p-1`, `text-popover-foreground`, `shadow-md`, `overflow-y-auto`, with open/close fade, zoom, and slide animations).
- `side`: preferred placement edge relative to the trigger (`SideBottom` by default).
- `align`: cross-axis alignment against the trigger (`overlay::AnchoredAlign::Center` by default).
- `side_offset`: gap in pixels between trigger and menu (`4` by default).
- `align_offset`: cross-axis nudge in pixels (`0` by default).
- `avoid_collisions`: when `true` (default), flips and shifts to stay within the viewport.
- `collision_padding`: `overlay::Insets` keeping the menu clear of viewport edges.
- `sticky_always`: keeps the menu clamped even if the trigger scrolls away (`false` by default).
- `hide_when_detached`: hides the menu with `data-hidden` when the trigger is clipped out of view (`false` by default).
- `loop`: when `true`, Down from the last item wraps to the first and Up from the first wraps to the last (`false` by default).
- `on`: `MenuContentCallbacks` for Escape, outside interaction, and close focus restoration.

```cpp
struct MenuItemProps {
  Str classes;
  bool inset = false;
  bool destructive = false;
  bool disabled = false;
  Fn<void(Event&)> on_select;
};
```

Props shared by `MenuItem`, `DropdownMenuItem`, and `ContextMenuItem`:

- `classes`: utility classes merged after the item row styles (`flex`, `items-center`, `gap-2`, `rounded-sm`, `px-2`, `py-1.5`, `text-sm`, accent highlight on focus, 16 px muted icons).
- `inset`: when `true`, adds `data-inset="true"` (`ps-8`, 32 px inline-start padding) so the label aligns with checkbox and radio items in the same menu (`false` by default).
- `destructive`: when `true`, sets `data-variant="destructive"` to tint text, icons, and focus highlight with the theme's destructive color (`false` by default).
- `disabled`: when `true`, sets `aria-disabled="true"` and `data-disabled=""`, removes the row from focus and keyboard navigation, dims it to 50% opacity, and ignores selection (`false` by default).
- `on_select`: called with a `Click` event when the item is activated by click, release after trigger drag, Enter, or Space; call `e.prevent_default()` inside `on_select` to keep the menu open after activation.

Example: `type_DropdownMenuProps.inc`, above.

```cpp
struct MenuCheckboxItemProps {
  Str classes;
  bool checked = false;
  bool indeterminate = false;
  bool disabled = false;
  Fn<void(bool checked)> on_checked_change;
  Fn<void(Event&)> on_select;
};
```

Props shared by `MenuCheckboxItem`, `DropdownMenuCheckboxItem`, and `ContextMenuCheckboxItem`:

- `classes`: utility classes merged after the checkbox row styles (`ps-8` inline-start padding reserving space for the 14 px indicator box, `pe-2`, `py-1.5`, `text-sm`).
- `checked`: boolean checked state (`false` by default); draws a 16 px check icon and sets `aria-checked="true"`, `data-state="checked"` when `true` and not `indeterminate`.
- `indeterminate`: when `true`, overrides `checked` visually and semantically with a minus icon, `aria-checked="mixed"`, and `data-state="indeterminate"` (`false` by default).
- `disabled`: disables focus, highlight, and toggling (`false` by default).
- `on_checked_change`: called after `on_select` with `indeterminate || !checked` (so activating an indeterminate item proposes `true`).
- `on_select`: runs before `on_checked_change`; calling `e.prevent_default()` keeps the menu open while still firing `on_checked_change`.

Example (`type_MenuCheckboxItemProps.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto status = use_state(true);
  auto minimap = use_state(false);
  return div("flex justify-center pt-4",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "View")),
          DropdownMenuContent({.classes = "w-48"},
              MenuCheckboxItem({
                      .checked = status.get(),
                      .on_checked_change = [status](bool v) { status.set(v); },
                      .on_select = [](Event& e) { e.prevent_default(); }},
                  "Status bar"),
              MenuCheckboxItem({.indeterminate = true}, "Side panels"),
              MenuCheckboxItem({
                      .checked = minimap.get(),
                      .on_checked_change = [minimap](bool v) { minimap.set(v); },
                      .on_select = [](Event& e) { e.prevent_default(); }},
                  "Minimap"),
              MenuCheckboxItem({.disabled = true}, "Rulers"))));
}
```

Renders `MenuCheckboxItem` inside an open `DropdownMenu` across all four states: checked (`Status bar`), indeterminate (`Side panels`), unchecked (`Minimap`), and disabled (`Rulers`). The stateful items call `e.prevent_default()` in `on_select` so toggling keeps the menu open.

```cpp
struct MenuRadioGroupProps {
  Str classes;
  Str value;
  Fn<void(Str value)> on_value_change;  // valid during the call only: copy it to keep it, e.g. [s](Str v) { s.set(String(v)); }
};
```

Props shared by `MenuRadioGroup`, `DropdownMenuRadioGroup`, and `ContextMenuRadioGroup`:

- `classes`: utility classes applied to the `role="group"` wrapper `<div>`.
- `value`: currently selected radio value; any descendant `MenuRadioItem` whose `value` matches displays a filled 8 px circle indicator.
- `on_value_change`: called with the chosen item's `Str` value after `on_select`. The passed `Str` is borrowed for the duration of the callback only, so copy it into a `String` (for example `[sort](Str v) { sort.set(String(v)); }`) before storing it.

Example (`type_MenuRadioGroupProps.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto sort = use_state(String("updated"));
  return div("flex justify-center pt-4",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Sort")),
          DropdownMenuContent({.classes = "w-44"},
              MenuRadioGroup({
                      .value = sort.get().str(),
                      .on_value_change = [sort](Str v) { sort.set(String(v)); }},
                  MenuRadioItem({.value = "updated"}, "Last modified"),
                  MenuRadioItem({.value = "name"}, "Name"),
                  MenuRadioItem({.value = "size"}, "File size")))));
}
```

Uses `MenuRadioGroup` inside an open `DropdownMenu` backed by `use_state(String("updated"))`. The `on_value_change` handler copies the borrowed `Str` into a new `String` so the selection persists across renders and updates the circular dot indicator immediately.

```cpp
struct MenuRadioItemProps {
  Str classes;
  Str value;
  bool disabled = false;
  Fn<void(Event&)> on_select;
};
```

Props shared by `MenuRadioItem`, `DropdownMenuRadioItem`, and `ContextMenuRadioItem`:

- `classes`: utility classes merged after the radio row styles (`ps-8`, `pe-2`, `py-1.5`, `text-sm`, accent highlight on focus).
- `value`: string identifier compared against the enclosing `MenuRadioGroupProps::value` and passed to `on_value_change` when selected.
- `disabled`: prevents focus, keyboard navigation, and selection while dimming the row (`false` by default).
- `on_select`: runs before the group's `on_value_change`; call `e.prevent_default()` to keep the menu open after changing selection.

Example (`type_MenuRadioItemProps.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto density = use_state(String("comfortable"));
  return div("flex justify-center pt-4",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Density")),
          DropdownMenuContent({.classes = "w-44"},
              MenuRadioGroup({
                      .value = density.get().str(),
                      .on_value_change = [density](Str v) { density.set(String(v)); }},
                  MenuRadioItem({.value = "comfortable"}, "Comfortable"),
                  MenuRadioItem({.value = "compact"}, "Compact"),
                  MenuRadioItem({.value = "touch", .disabled = true}, "Touch")))));
}
```

Shows three `MenuRadioItem` rows inside `MenuRadioGroup`: active `Comfortable`, selectable `Compact`, and disabled `Touch`. Disabled radio items carry `data-disabled=""` and `aria-disabled="true"`, are skipped by Up/Down arrow navigation, and cannot change the group's value.

```cpp
struct MenuLabelProps {
  Str classes;
  bool inset = false;
};
```

Props shared by `DropdownMenuLabel` and `ContextMenuLabel`:

- `classes`: utility classes merged after the label styles (`px-2`, `py-1.5`, `text-sm`, `font-medium`; `ContextMenuLabel` also sets `text-foreground`).
- `inset`: when `true`, sets `data-inset="true"` (`ps-8`) so the heading lines up with checkbox, radio, or inset menu items (`false` by default).

Example (`type_MenuLabelProps.inc`):

```cpp
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto outline = use_state(true);
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-52 h-28 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click here")->attr("id", "label-area")),
          ContextMenuContent({.classes = "w-48"},
              ContextMenuLabel({}, "Document"),
              ContextMenuItem({}, "Rename"),
              ContextMenuSeparator({}),
              ContextMenuLabel({.inset = true}, "Display"),
              ContextMenuCheckboxItem({
                      .checked = outline.get(),
                      .on_checked_change = [outline](bool v) { outline.set(v); }},
                  "Show outline"))));
}
```

Demonstrates `MenuLabelProps` on `ContextMenuLabel` in both standard (`Document`) and inset (`Display`, `.inset = true`) alignments. Setting `inset` adds `ps-8` so section headers line up with the text column of checkbox and radio rows below them.

```cpp
struct MenuPartProps {
  Str classes;
};
```

Minimal class-override props shared by structural helpers (`DropdownMenuGroup`, `DropdownMenuSeparator`, `DropdownMenuShortcut`, `ContextMenuGroup`, `ContextMenuSeparator`, `ContextMenuShortcut`):

- `classes`: utility classes merged after the part's built-in styles (or applied directly on `Group`, which has no default classes).

Example (`type_MenuPartProps.inc`):

```cpp
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-52 h-28 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click here")->attr("id", "group-area")),
          ContextMenuContent({.classes = "w-48"},
              ContextMenuGroup({},
                  ContextMenuItem({}, "Cut", ContextMenuShortcut({}, "Ctrl+X")),
                  ContextMenuItem({}, "Copy", ContextMenuShortcut({}, "Ctrl+C"))),
              ContextMenuSeparator({}),
              ContextMenuItem({}, "Paste", ContextMenuShortcut({}, "Ctrl+V")))));
}
```

Combines `ContextMenuGroup`, `ContextMenuSeparator`, and `ContextMenuShortcut` using `MenuPartProps`. Shortcuts sit at the inline end (`ms-auto`) in muted extra-small tracked text alongside their action labels while the group wraps `Cut` and `Copy` under `role="group"`.

```cpp
struct MenuSubProps {
  overlay::Controlled<bool> open;
  bool default_open = false;
  Fn<void(bool open)> on_open_change;
};
```

Root configuration for `MenuSub`, `DropdownMenuSub`, and `ContextMenuSub`:

- `open`: optional `overlay::Controlled<bool>` for controlled submenu visibility.
- `default_open`: initial open state when uncontrolled (`false`). Note that `MenuSub` automatically closes whenever its parent menu closes (`use_effect` watching parent open state).
- `on_open_change`: notified with the next boolean state whenever the submenu opens or closes.

Example (`type_MenuSubProps.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto sub_open = use_state(false);
  return div("pt-4 pl-6",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "File")),
          DropdownMenuContent({.classes = "w-44", .align = overlay::AnchoredAlign::Start},
              MenuItem({}, "Save"),
              MenuSub({
                      .open = sub_open.get(),
                      .on_open_change = [sub_open](bool v) { sub_open.set(v); }},
                  MenuSubTrigger({}, "Export"),
                  MenuSubContent({.classes = "w-40"},
                      MenuItem({}, "PDF"),
                      MenuItem({}, "Markdown"),
                      MenuItem({}, "Plain text"))),
              DropdownMenuSeparator({}),
              MenuItem({}, "Print"))));
}
```

Controls a nested `MenuSub` inside a `DropdownMenu` with `open` and `on_open_change` so both levels appear side by side when `Export` opens. Selecting `PDF`, `Markdown`, or `Plain text` closes the entire menu tree at once.

```cpp
struct MenuSubTriggerProps {
  Str classes;
  bool inset = false;
  bool disabled = false;
};
```

Props shared by `MenuSubTrigger`, `DropdownMenuSubTrigger`, and `ContextMenuSubTrigger`:

- `classes`: utility classes merged after the sub-trigger row styles (highlights on focus and while `data-state="open"`, and automatically appends a 16 px `ChevronRight` icon that rotates in RTL). Note that `ContextMenuSubTrigger` omits the default `gap-2` present on `DropdownMenuSubTrigger`.
- `inset`: when `true`, adds `data-inset="true"` (`ps-8`) to align with checkbox and radio items (`false` by default).
- `disabled`: sets `data-disabled=""` and `aria-disabled="true"`, preventing focus, hover-open, click, and arrow-key opening (`false` by default). Neither `kDropdownMenuSubTrigger` nor `kContextMenuSubTrigger` includes `data-[disabled]:opacity-50`, so disabled sub-triggers render at full opacity unless the caller passes `data-[disabled]:opacity-50` in `classes`.

Example (`type_MenuSubTriggerProps.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto pub = use_state(true);
  return div("pt-4 pl-6",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Share")),
          DropdownMenuContent({.classes = "w-44", .align = overlay::AnchoredAlign::Start},
              MenuCheckboxItem({
                      .checked = pub.get(),
                      .on_checked_change = [pub](bool v) { pub.set(v); }},
                  "Public link"),
              MenuSub({},
                  MenuSubTrigger({.inset = true}, "Invite"),
                  MenuSubContent({.classes = "w-40"},
                      MenuItem({}, "Email"),
                      MenuItem({}, "Copy link"))),
              MenuSub({},
                  MenuSubTrigger({.inset = true, .disabled = true}, "Transfer"),
                  MenuSubContent({},
                      MenuItem({}, "Another team"))))));
}
```

Pairs an inset `MenuSubTrigger` (`Invite`) with a disabled `MenuSubTrigger` (`Transfer`) below a checkbox item. Inset padding adds `ps-8` so both sub-triggers align with the `Public link` text rather than its check icon, while `Transfer` ignores hover and arrow keys.

```cpp
struct MenuSubContentProps {
  Str classes;
  overlay::AnchoredAlign align = overlay::AnchoredAlign::Start;
  f32 side_offset = 0;
  f32 align_offset = 0;
  bool avoid_collisions = true;
  overlay::Insets collision_padding;
  bool loop = false;
  MenuContentCallbacks on;
};
```

Positioning, loop, and callback configuration for `MenuSubContent`, `DropdownMenuSubContent`, and `ContextMenuSubContent`:

- `classes`: utility classes merged after the submenu popover surface (`min-w-[8rem]`, `rounded-md`, `border`, `bg-popover`, `p-1`, `text-popover-foreground`, `shadow-lg`, `overflow-hidden`). Submenu placement is fixed to `SideRight` in LTR and `SideLeft` in RTL.
- `align`: cross-axis alignment against the sub-trigger (`overlay::AnchoredAlign::Start` by default).
- `side_offset`: gap in pixels between parent menu and submenu (`0` by default).
- `align_offset`: cross-axis offset in pixels (`0` by default).
- `avoid_collisions`: flips or shifts when near viewport edges (`true` by default).
- `collision_padding`: `overlay::Insets` from viewport edges.
- `loop`: wraps Up/Down arrow navigation inside the submenu (`false` by default).
- `on`: `MenuContentCallbacks` for Escape and outside interaction (`on_close_auto_focus` is ignored on submenus).

Example (`type_MenuSubContentProps.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-6",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Insert")),
          DropdownMenuContent({.classes = "w-44", .align = overlay::AnchoredAlign::Start},
              MenuItem({}, "Heading"),
              MenuSub({},
                  MenuSubTrigger({}, "Block"),
                  MenuSubContent({.classes = "w-44", .side_offset = 4, .loop = true},
                      MenuItem({}, "Table"),
                      MenuItem({}, "Code block"),
                      MenuItem({}, "Callout"))))));
}
```

Configures `MenuSubContentProps` with `.classes = "w-44"`, `.side_offset = 4`, and `.loop = true`. Pressing ArrowRight (or ArrowLeft in RTL) opens and enters the submenu, pressing Up/Down wraps between `Table` and `Callout`, and ArrowLeft closes back to `Block`.

```cpp
struct ContextMenuProps {
  Fn<void(bool open)> on_open_change;
  bool modal = true;
};
```

Root configuration for `ContextMenu`:

- `on_open_change`: called with the next boolean open state when the context menu opens or closes. Unlike `DropdownMenu`, `ContextMenu` is always uncontrolled and opens only on a `ContextMenu` event (secondary click, Menu key, or Shift+F10).
- `modal`: when `true` (default), traps focus inside the menu and marks the background inert; a fresh secondary click inside the enabled trigger while open repositions the menu at the new pointer coordinates without dismissing it.

Example (`type_ContextMenuProps.inc`):

```cpp
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-4",
      ContextMenu({.modal = true},
          ContextMenuTrigger({},
              div("w-52 h-28 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click canvas")->attr("id", "canvas")),
          ContextMenuContent({.classes = "w-44"},
              ContextMenuItem({}, "Inspect"),
              ContextMenuItem({}, "Copy path"),
              ContextMenuSeparator({}),
              ContextMenuItem({.destructive = true}, "Clear"))));
}
```

Mounts a modal `ContextMenu` over a dashed canvas target. Secondary-clicking the target dispatches `EventType::ContextMenu`, placing `ContextMenuContent` at the click coordinates with `Inspect`, `Copy path`, a separator, and destructive `Clear` while trapping focus inside the menu layer.

```cpp
struct ContextMenuTriggerProps {
  Str classes;
  bool disabled = false;
};
```

Props for `ContextMenuTrigger`:

- `classes`: utility classes applied to the fallback `<span>` wrapper when the trigger does not wrap a single element child. When wrapping one element child, `ContextMenuTrigger` clones that element (`asChild`) and leaves its classes intact.
- `disabled`: when `true`, sets `data-disabled=""` and ignores `EventType::ContextMenu` so right-clicking does not open the menu (`false` by default).

Example (`type_ContextMenuTriggerProps.inc`):

```cpp
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-4 flex gap-3",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-44 h-24 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Active note")->attr("id", "note-card")),
          ContextMenuContent({.classes = "w-44"},
              ContextMenuItem({}, "Rename"),
              ContextMenuItem({}, "Pin note"),
              ContextMenuItem({}, "Archive"))),
      ContextMenu({},
          ContextMenuTrigger({.disabled = true},
              div("w-44 h-24 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground opacity-50",
                  "Locked note")),
          ContextMenuContent({},
              ContextMenuItem({}, "Rename"))));
}
```

Shows two `ContextMenuTrigger` targets side by side: an enabled `Active note` box whose cloned `<div>` opens its menu on right-click, and a `.disabled = true` `Locked note` box that refuses context-menu events.

```cpp
struct ContextMenuContentProps {
  Str classes;
  Side side = SideRight;
  f32 align_offset = 0;
  bool avoid_collisions = true;
  overlay::Insets collision_padding;
  bool loop = false;
  MenuContentCallbacks on;
};
```

Positioning, loop, and callback configuration for `ContextMenuContent`:

- `classes`: utility classes merged after the popover surface (`min-w-[8rem]`, `rounded-md`, `border`, `bg-popover`, `p-1`, `shadow-md`).
- `side`: preferred side relative to the zero-size anchor point at the pointer (`SideRight` by default; `align` is fixed to `Start` and `side_offset` is fixed to `2` px).
- `align_offset`: vertical (or cross-axis) pixel offset from the pointer (`0` by default).
- `avoid_collisions`: flips or shifts inside the viewport when the pointer is near an edge (`true` by default).
- `collision_padding`: `overlay::Insets` keeping the menu away from viewport edges.
- `loop`: wraps Up/Down keyboard navigation (`false` by default).
- `on`: `MenuContentCallbacks` for Escape, outside interaction, and close focus restoration.

Example (`type_ContextMenuContentProps.inc`):

```cpp
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-52 h-28 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click preview")->attr("id", "preview")),
          ContextMenuContent({.classes = "w-48", .side = SideRight, .align_offset = -4, .loop = true},
              ContextMenuItem({}, "Open"),
              ContextMenuItem({}, "Reload"),
              ContextMenuSeparator({}),
              ContextMenuItem({}, "View source"))));
}
```

Passes `.classes = "w-48"`, `.side = SideRight`, `.align_offset = -4`, and `.loop = true` to `ContextMenuContent`. Because `align` is fixed to `Start` with a 2 px side offset, the menu opens directly beside the pointer click.

```cpp
template<typename... C> LibraryNode<detail::MenuItem> MenuItem(const MenuItemProps& p, C&&... children);
```

Shared interactive menu item (`role="menuitem"`, `tabIndex="-1"`). Reads its visual styling and `data-slot` (`dropdown-menu-item` or `context-menu-item`) from the enclosing menu content context. Hovering focuses the row, leaving returns focus to the content container, and activating via click, pointer release after a trigger press-drag, Enter, or Space runs `on_select` and closes the entire menu tree unless `e.prevent_default()` is called.

Example (`MenuItem.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/menu.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex justify-center pt-4",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Edit")),
          DropdownMenuContent({.classes = "w-48"},
              MenuItem({}, icon("", icons::Copy), "Copy"),
              MenuItem({.inset = true}, "Select all"),
              MenuItem({.disabled = true}, "Redo"),
              DropdownMenuSeparator({}),
              MenuItem({.destructive = true}, icon("", icons::Trash), "Delete"))));
}
```

Displays `MenuItem` in all four configurations inside a `DropdownMenu`: default with a leading 16 px icon (`Copy`), `.inset = true` (`Select all`), `.disabled = true` (`Redo`), and `.destructive = true` with a trash icon (`Delete`).

```cpp
template<typename... C> LibraryNode<detail::MenuCheckboxItem> MenuCheckboxItem(const MenuCheckboxItemProps& p, C&&... children);
```

Shared toggleable menu item (`role="menuitemcheckbox"`, `tabIndex="-1"`). Renders an inline-start 14 px indicator slot showing a check icon when `checked`, a minus icon when `indeterminate`, or empty space when unchecked, and mirrors state in `aria-checked` (`true`, `false`, or `mixed`) and `data-state` (`checked`, `unchecked`, or `indeterminate`). Activation runs `on_select`, then `on_checked_change(indeterminate || !checked)`, then closes the menu tree unless `on_select` calls `e.prevent_default()`.

Example: `type_MenuCheckboxItemProps.inc`, above.

```cpp
template<typename... C> LibraryNode<detail::MenuRadioGroup> MenuRadioGroup(const MenuRadioGroupProps& p, C&&... children);
```

Shared radio group container (`role="group"`) providing `value` and `on_value_change` over context to descendant `MenuRadioItem` (or `DropdownMenuRadioItem` / `ContextMenuRadioItem`) rows. Inherits `data-slot` (`dropdown-menu-radio-group` or `context-menu-radio-group`) from the enclosing menu.

Example: `type_MenuRadioGroupProps.inc`, above.

```cpp
template<typename... C> LibraryNode<detail::MenuRadioItem> MenuRadioItem(const MenuRadioItemProps& p, C&&... children);
```

Shared mutually exclusive menu item (`role="menuitemradio"`, `tabIndex="-1"`). Compares `p.value` against the enclosing `MenuRadioGroup`'s `value`, rendering a filled 8 px circle indicator (`icons::Circle`) and `aria-checked="true"`, `data-state="checked"` when selected. Activating runs `on_select`, invokes the group's `on_value_change(p.value)`, and closes the menu tree unless `on_select` prevents default.

Example: `type_MenuRadioItemProps.inc`, above.

```cpp
template<typename... C> LibraryNode<detail::MenuSub> MenuSub(const MenuSubProps& p, C&&... children);
```

Shared submenu provider connecting a `MenuSubTrigger` and `MenuSubContent` to their parent menu level. Inherits the parent's dropdown or context styling and root close handle, automatically resets to closed whenever its parent closes, and allows controlled or uncontrolled open state through `MenuSubProps`.

Example: `type_MenuSubProps.inc`, above.

```cpp
template<typename... C> LibraryNode<detail::MenuSubTrigger> MenuSubTrigger(const MenuSubTriggerProps& p, C&&... children);
```

Shared submenu trigger row (`role="menuitem"`, `aria-haspopup="menu"`, `aria-expanded`, `aria-controls`). Appends an inline-end `ChevronRight` icon (rotated in RTL). Opens its `MenuSubContent` after a 100 ms pointer hover delay, on click, or on Enter, Space, or ArrowRight (ArrowLeft in RTL). Leaving the trigger while the submenu is open creates a 5-point convex-hull grace polygon toward the submenu content for 300 ms so diagonal pointer movement into the submenu does not prematurely close it.

Example: `type_MenuSubTriggerProps.inc`, above.

```cpp
template<typename... C> LibraryNode<detail::MenuSubContent> MenuSubContent(const MenuSubContentProps& p, C&&... children);
```

Shared submenu surface (`role="menu"`, `aria-orientation="vertical"`) portaled into the top layer beside its `MenuSubTrigger` (`SideRight` in LTR, `SideLeft` in RTL). Pressing ArrowLeft (ArrowRight in RTL) closes the submenu and returns focus to its trigger; pressing Escape closes the entire menu tree. Pointer-opened submenus leave focus on the trigger until the user moves into the submenu or presses a key.

Example: `type_MenuSubContentProps.inc`, above.

```cpp
template<typename... C> LibraryNode<detail::DropdownMenu> DropdownMenu(const DropdownMenuProps& p, C&&... children);
```

Root provider for a trigger-anchored dropdown menu. Manages controlled or uncontrolled `open` state via `DropdownMenuProps`, generates unique trigger and content IDs for `aria-controls` and `aria-labelledby`, and coordinates modal focus trapping and dismissal across all nested submenus.

```cpp
template<typename... C> LibraryNode<detail::DropdownMenuTrigger> DropdownMenuTrigger(const MenuTriggerProps& p, C&&... children);
```

Trigger control for `DropdownMenu` (`aria-haspopup="menu"`, `aria-expanded`, `aria-controls`, `data-state="open"|"closed"`). Clones a single element child (`asChild`, preserving its `Button` styling and `data-slot`) or renders a fallback `<button type="button">` with `p.classes`. Toggles on primary pointer press (excluding Ctrl+click) and supports press-drag-release onto a menu item; opens via Enter, Space, or ArrowDown when focused.

```cpp
template<typename... C> LibraryNode<detail::DropdownMenuContent> DropdownMenuContent(const MenuContentProps& p, C&&... children);
```

Anchored top-layer menu surface (`role="menu"`, `aria-orientation="vertical"`, `data-slot="dropdown-menu-content"`) for `DropdownMenu`. Unmounts completely when closed and its exit animation finishes. Opening by keyboard focuses the first enabled item; opening by pointer focuses the content container (`tabIndex="-1"`). Supports Up/Down/Home/End navigation, type-ahead prefix matching, Escape dismissal, and outside-click dismissal.

```cpp
template<typename... C> LibraryNode<detail::DropdownMenuItem> DropdownMenuItem(const MenuItemProps& p, C&&... children);
```

Dropdown-menu alias forwarding directly to `MenuItem` with `data-slot="dropdown-menu-item"` inherited from `DropdownMenu`. Supports leading icons, `inset` alignment, `disabled` rows, `destructive` styling, and `on_select` with optional `e.prevent_default()` to keep the menu open after selection.

Example: `type_DropdownMenuProps.inc`, above.

```cpp
template<typename... C> LibraryNode<detail::DropdownMenuCheckboxItem> DropdownMenuCheckboxItem(const MenuCheckboxItemProps& p, C&&... children);
```

Dropdown-menu alias forwarding directly to `MenuCheckboxItem` with `data-slot="dropdown-menu-checkbox-item"`. Pair with `use_state<bool>` and call `e.prevent_default()` in `on_select` when users should toggle multiple checkboxes before dismissing the menu.

Example (`DropdownMenuCheckboxItem.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto author = use_state(true);
  auto updated = use_state(true);
  auto tags = use_state(false);
  return div("flex justify-center pt-4",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Columns")),
          DropdownMenuContent({.classes = "w-44"},
              DropdownMenuCheckboxItem({
                      .checked = author.get(),
                      .on_checked_change = [author](bool v) { author.set(v); },
                      .on_select = [](Event& e) { e.prevent_default(); }},
                  "Author"),
              DropdownMenuCheckboxItem({
                      .checked = updated.get(),
                      .on_checked_change = [updated](bool v) { updated.set(v); },
                      .on_select = [](Event& e) { e.prevent_default(); }},
                  "Updated"),
              DropdownMenuCheckboxItem({
                      .checked = tags.get(),
                      .on_checked_change = [tags](bool v) { tags.set(v); },
                      .on_select = [](Event& e) { e.prevent_default(); }},
                  "Tags"))));
}
```

Renders three stateful `DropdownMenuCheckboxItem` rows (`Author`, `Updated`, `Tags`) inside a `DropdownMenu`. Each item updates its boolean state in `on_checked_change` and prevents default in `on_select` so the user can toggle several columns in one pass.

```cpp
template<typename... C> LibraryNode<detail::DropdownMenuRadioGroup> DropdownMenuRadioGroup(const MenuRadioGroupProps& p, C&&... children);
```

Dropdown-menu alias forwarding directly to `MenuRadioGroup` with `data-slot="dropdown-menu-radio-group"`. Wraps a set of `DropdownMenuRadioItem` options in a semantic `role="group"` container and reports selection changes through `on_value_change` with a borrowed `Str`.

Example (`DropdownMenuRadioGroup.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto mode = use_state(String("system"));
  return div("flex justify-center pt-4",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Appearance")),
          DropdownMenuContent({.classes = "w-44"},
              DropdownMenuRadioGroup({
                      .value = mode.get().str(),
                      .on_value_change = [mode](Str v) { mode.set(String(v)); }},
                  DropdownMenuRadioItem({.value = "light"}, "Light"),
                  DropdownMenuRadioItem({.value = "dark"}, "Dark"),
                  DropdownMenuRadioItem({.value = "system"}, "System")))));
}
```

Groups three appearance choices (`Light`, `Dark`, `System`) inside `DropdownMenuRadioGroup`, storing the active choice in `String` state and copying the borrowed `Str` argument inside `on_value_change` so the active dot moves reliably on selection.

```cpp
template<typename... C> LibraryNode<detail::DropdownMenuRadioItem> DropdownMenuRadioItem(const MenuRadioItemProps& p, C&&... children);
```

Dropdown-menu alias forwarding directly to `MenuRadioItem` with `data-slot="dropdown-menu-radio-item"`. Displays an 8 px dot indicator (`icons::Circle`) and `aria-checked="true"` when its `value` matches the enclosing `DropdownMenuRadioGroup`'s `value`.

Example (`DropdownMenuRadioItem.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto zoom = use_state(String("100"));
  return div("flex justify-center pt-4",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Zoom")),
          DropdownMenuContent({.classes = "w-40"},
              DropdownMenuRadioGroup({
                      .value = zoom.get().str(),
                      .on_value_change = [zoom](Str v) { zoom.set(String(v)); }},
                  DropdownMenuRadioItem({.value = "75"}, "75%"),
                  DropdownMenuRadioItem({.value = "100"}, "100%"),
                  DropdownMenuRadioItem({.value = "125"}, "125%"),
                  DropdownMenuRadioItem({.value = "200", .disabled = true}, "200%")))));
}
```

Shows four `DropdownMenuRadioItem` percentages (`75%`, `100%`, `125%`, and disabled `200%`) inside a `DropdownMenuRadioGroup`. The active `100%` entry carries `aria-checked="true"` and the circular dot marker while `200%` is skipped by keyboard navigation.

```cpp
template<typename... C> LibraryNode<detail::DropdownMenuSub> DropdownMenuSub(const MenuSubProps& p, C&&... children);
```

Dropdown-menu alias forwarding directly to `MenuSub`. Wrap a `DropdownMenuSubTrigger` and `DropdownMenuSubContent` inside `DropdownMenuSub` to nest secondary actions cleanly beside the parent menu, closing automatically whenever the parent dropdown closes.

Example (`DropdownMenuSub.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-6",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Move")),
          DropdownMenuContent({.classes = "w-44", .align = overlay::AnchoredAlign::Start},
              DropdownMenuItem({}, "Pin to top"),
              DropdownMenuSub({},
                  DropdownMenuSubTrigger({}, "Folders"),
                  DropdownMenuSubContent({.classes = "w-40"},
                      DropdownMenuItem({}, "Inbox"),
                      DropdownMenuItem({}, "Projects"),
                      DropdownMenuItem({}, "Archive"))))));
}
```

Nests a `DropdownMenuSub` (`Folders`) inside a `DropdownMenu` so activating the `Folders` sub-trigger opens the submenu beside the parent menu showing `Inbox`, `Projects`, and `Archive`. Choosing any folder item dismisses both menu levels.

```cpp
template<typename... C> LibraryNode<detail::DropdownMenuSubTrigger> DropdownMenuSubTrigger(const MenuSubTriggerProps& p, C&&... children);
```

Dropdown-menu alias forwarding directly to `MenuSubTrigger` with `data-slot="dropdown-menu-sub-trigger"` and `gap-2` spacing between leading icons, text, and the automatic trailing `ChevronRight` icon that rotates in right-to-left layouts.

Example (`DropdownMenuSubTrigger.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/menu.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-6",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Tools")),
          DropdownMenuContent({.classes = "w-44", .align = overlay::AnchoredAlign::Start},
              DropdownMenuSub({},
                  DropdownMenuSubTrigger({}, icon("", icons::Share), "Send to"),
                  DropdownMenuSubContent({.classes = "w-40"},
                      DropdownMenuItem({}, icon("", icons::Mail), "Email"),
                      DropdownMenuItem({}, icon("", icons::Link), "Copy link"))),
              DropdownMenuItem({}, icon("", icons::Download), "Download"))));
}
```

Places a leading `icons::Share` inside `DropdownMenuSubTrigger` (`Send to`) alongside a sibling `Download` item, opening a submenu of icon-labeled destinations (`Email`, `Copy link`) while inheriting `gap-2` icon spacing automatically.

```cpp
template<typename... C> LibraryNode<detail::DropdownMenuSubContent> DropdownMenuSubContent(const MenuSubContentProps& p, C&&... children);
```

Dropdown-menu alias forwarding directly to `MenuSubContent` with `data-slot="dropdown-menu-sub-content"`. Anchors to the inline end of its `DropdownMenuSubTrigger` (`SideRight` in LTR, `SideLeft` in RTL) and inherits the root menu's dismissal handle.

Example (`DropdownMenuSubContent.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-6",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Format")),
          DropdownMenuContent({.classes = "w-44", .align = overlay::AnchoredAlign::Start},
              DropdownMenuSub({},
                  DropdownMenuSubTrigger({}, "Turn into"),
                  DropdownMenuSubContent({.classes = "w-44", .side_offset = 2},
                      DropdownMenuItem({}, "Heading"),
                      DropdownMenuItem({}, "Bullet list"),
                      DropdownMenuItem({}, "Quote"))))));
}
```

Sizes a `DropdownMenuSubContent` to `w-44` with a 2 px `side_offset` from its `Turn into` sub-trigger, displaying three block conversion actions (`Heading`, `Bullet list`, `Quote`) inside a top-layer popover surface with `shadow-lg`.

```cpp
template<typename... C> Node* DropdownMenuLabel(const MenuLabelProps& p, C&&... children);
```

Plain builder (call directly without `component`) emitting a non-interactive section heading `<div>` with `data-slot="dropdown-menu-label"`, `px-2 py-1.5 text-sm font-medium`, and optional `data-inset="true"` (`ps-8`) when `MenuLabelProps::inset` is `true`.

Example (`DropdownMenuLabel.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto mentions = use_state(true);
  return div("flex justify-center pt-4",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Account")),
          DropdownMenuContent({.classes = "w-48"},
              DropdownMenuLabel({}, "Workspace"),
              DropdownMenuItem({}, "Settings"),
              DropdownMenuItem({}, "Members"),
              DropdownMenuSeparator({}),
              DropdownMenuLabel({.inset = true}, "Alerts"),
              DropdownMenuCheckboxItem({
                      .checked = mentions.get(),
                      .on_checked_change = [mentions](bool v) { mentions.set(v); }},
                  "Mentions"))));
}
```

Combines a flush `DropdownMenuLabel` (`Workspace`) over plain items with an `.inset = true` `DropdownMenuLabel` (`Alerts`) over a `DropdownMenuCheckboxItem` so headings stay vertically aligned with the labels of their section rows.

```cpp
template<typename... C> Node* DropdownMenuGroup(const MenuPartProps& p, C&&... children);
```

Plain builder (call directly without `component`) wrapping related dropdown items in `<div role="group" data-slot="dropdown-menu-group">` with optional `MenuPartProps::classes`. Groups convey semantic boundaries to assistive technology without adding visual chrome on their own.

Example (`DropdownMenuGroup.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex justify-center pt-4",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "File")),
          DropdownMenuContent({.classes = "w-44"},
              DropdownMenuGroup({},
                  DropdownMenuItem({}, "New"),
                  DropdownMenuItem({}, "Open")),
              DropdownMenuSeparator({}),
              DropdownMenuGroup({},
                  DropdownMenuItem({}, "Export"),
                  DropdownMenuItem({}, "Print")))));
}
```

Splits four file actions into two semantic `DropdownMenuGroup` containers (`New`/`Open` and `Export`/`Print`) divided visually by a `DropdownMenuSeparator`, exposing both sections as distinct `role="group"` blocks to assistive technology.

```cpp
inline Node* DropdownMenuSeparator(const MenuPartProps& p);
```

Plain builder emitting `<div role="separator" aria-orientation="horizontal" data-slot="dropdown-menu-separator">` styled with `bg-border -mx-1 my-1 h-px`, stretching 4 px into the menu's horizontal padding to span from border to border.

Example (`DropdownMenuSeparator.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex justify-center pt-4",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Page")),
          DropdownMenuContent({.classes = "w-44"},
              DropdownMenuItem({}, "Rename"),
              DropdownMenuItem({}, "Duplicate"),
              DropdownMenuSeparator({}),
              DropdownMenuItem({.destructive = true}, "Delete"))));
}
```

Places `DropdownMenuSeparator` between routine actions (`Rename`, `Duplicate`) and a destructive action (`Delete`) inside a `DropdownMenuContent`. The negative horizontal margin (`-mx-1`) extends the 1 px border line across the full popover width.

```cpp
template<typename... C> Node* DropdownMenuShortcut(const MenuPartProps& p, C&&... children);
```

Plain builder (call directly without `component`) emitting a muted inline-end hint `<span>` (`data-slot="dropdown-menu-shortcut"`, `ms-auto text-xs tracking-widest text-muted-foreground`). Place it as the last child of a `DropdownMenuItem`; it is purely visual and does not bind keyboard shortcuts.

Example (`DropdownMenuShortcut.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex justify-center pt-4",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Commands")),
          DropdownMenuContent({.classes = "w-48"},
              DropdownMenuItem({}, "Save", DropdownMenuShortcut({}, "Ctrl+S")),
              DropdownMenuItem({}, "Find", DropdownMenuShortcut({}, "Ctrl+F")),
              DropdownMenuItem({}, "Print", DropdownMenuShortcut({}, "Ctrl+P")))));
}
```

Appends `DropdownMenuShortcut` hints (`Ctrl+S`, `Ctrl+F`, `Ctrl+P`) inside three `DropdownMenuItem` rows. The `ms-auto` utility pushes every hint flush to the trailing edge regardless of label width, keeping shortcut columns cleanly aligned.

```cpp
template<typename... C> LibraryNode<detail::ContextMenu> ContextMenu(const ContextMenuProps& p, C&&... children);
```

Root provider for a pointer-anchored context menu. Tracks uncontrolled open state and a zero-size `Rect` anchor updated on every `EventType::ContextMenu` event (secondary mouse button, Menu key, or Shift+F10), and propagates context-menu styles and `data-slot` names to all nested items and submenus.

Example: `type_ContextMenuProps.inc`, above.

```cpp
template<typename... C> LibraryNode<detail::ContextMenuTrigger> ContextMenuTrigger(const ContextMenuTriggerProps& p, C&&... children);
```

Target wrapper for `ContextMenu` (`data-slot="context-menu-trigger"` unless cloned child sets its own slot). Clones a single element child (`asChild`) or wraps children in a `<span>`. On `EventType::ContextMenu` (when not disabled), prevents the default event, records the pointer coordinates, and opens `ContextMenuContent` at that point.

Example: `type_ContextMenuTriggerProps.inc`, above.

```cpp
template<typename... C> LibraryNode<detail::ContextMenuContent> ContextMenuContent(const ContextMenuContentProps& p, C&&... children);
```

Pointer-anchored top-layer menu surface (`role="menu"`, `aria-orientation="vertical"`, `data-slot="context-menu-content"`) for `ContextMenu`. Anchors to the recorded pointer coordinates with `SideRight`, `AnchoredAlign::Start`, and a 2 px side offset, flipping automatically when near viewport edges. While modal and open, a second right-click inside the enabled trigger repositions the menu without dismissing it.

Example: `type_ContextMenuContentProps.inc`, above.

```cpp
template<typename... C> LibraryNode<detail::ContextMenuItem> ContextMenuItem(const MenuItemProps& p, C&&... children);
```

Context-menu alias forwarding directly to `MenuItem` with `data-slot="context-menu-item"` inherited from `ContextMenu`. Supports leading 16 px icons, `inset` alignment, `disabled` rows, `destructive` red tinting, and `on_select` activation callbacks.

Example (`ContextMenuItem.inc`):

```cpp
#include "ui/components/menu.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-52 h-28 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click row")->attr("id", "row")),
          ContextMenuContent({.classes = "w-48"},
              ContextMenuItem({}, icon("", icons::FolderOpen), "Open"),
              ContextMenuItem({.inset = true}, "Pin"),
              ContextMenuItem({.disabled = true}, "Restore"),
              ContextMenuSeparator({}),
              ContextMenuItem({.destructive = true}, icon("", icons::Trash), "Remove"))));
}
```

Shows `ContextMenuItem` across default icon (`Open`), inset (`Pin`), disabled (`Restore`), and destructive icon (`Remove`) states inside a `ContextMenu`. Clicking any enabled row runs `on_select` and dismisses the menu unless default is prevented.

```cpp
template<typename... C> LibraryNode<detail::ContextMenuCheckboxItem> ContextMenuCheckboxItem(const MenuCheckboxItemProps& p, C&&... children);
```

Context-menu alias forwarding directly to `MenuCheckboxItem` with `data-slot="context-menu-checkbox-item"`. Supports `checked`, `indeterminate`, `disabled`, `on_checked_change`, and `on_select`, displaying a check or minus icon inside the leading 14 px indicator box.

Example (`ContextMenuCheckboxItem.inc`):

```cpp
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto wrap = use_state(true);
  auto lines = use_state(true);
  auto ws = use_state(false);
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-52 h-28 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click editor")->attr("id", "editor")),
          ContextMenuContent({.classes = "w-48"},
              ContextMenuCheckboxItem({
                      .checked = wrap.get(),
                      .on_checked_change = [wrap](bool v) { wrap.set(v); },
                      .on_select = [](Event& e) { e.prevent_default(); }},
                  "Word wrap"),
              ContextMenuCheckboxItem({
                      .checked = lines.get(),
                      .on_checked_change = [lines](bool v) { lines.set(v); },
                      .on_select = [](Event& e) { e.prevent_default(); }},
                  "Line numbers"),
              ContextMenuCheckboxItem({
                      .checked = ws.get(),
                      .on_checked_change = [ws](bool v) { ws.set(v); },
                      .on_select = [](Event& e) { e.prevent_default(); }},
                  "Whitespace"))));
}
```

Displays three stateful `ContextMenuCheckboxItem` toggles (`Word wrap`, `Line numbers`, `Whitespace`) that call `e.prevent_default()` in `on_select` so multiple editor toggles can be changed in sequence without reopening the context menu.

```cpp
template<typename... C> LibraryNode<detail::ContextMenuRadioGroup> ContextMenuRadioGroup(const MenuRadioGroupProps& p, C&&... children);
```

Context-menu alias forwarding directly to `MenuRadioGroup` with `data-slot="context-menu-radio-group"`. Wraps a set of `ContextMenuRadioItem` entries under `role="group"`, holds the active `value`, and notifies `on_value_change` when selection changes.

Example (`ContextMenuRadioGroup.inc`):

```cpp
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto order = use_state(String("date"));
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-52 h-28 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click list")->attr("id", "list")),
          ContextMenuContent({.classes = "w-44"},
              ContextMenuRadioGroup({
                      .value = order.get().str(),
                      .on_value_change = [order](Str v) { order.set(String(v)); }},
                  ContextMenuRadioItem({.value = "date"}, "Date"),
                  ContextMenuRadioItem({.value = "title"}, "Title"),
                  ContextMenuRadioItem({.value = "priority"}, "Priority")))));
}
```

Provides a three-option `ContextMenuRadioGroup` (`Date`, `Title`, `Priority`) backed by `String` state so secondary-clicking the list lets the user switch sort order while copying the borrowed `Str` into persistent state.

```cpp
template<typename... C> LibraryNode<detail::ContextMenuRadioItem> ContextMenuRadioItem(const MenuRadioItemProps& p, C&&... children);
```

Context-menu alias forwarding directly to `MenuRadioItem` with `data-slot="context-menu-radio-item"`. Marks the matching item with an 8 px filled circle indicator (`icons::Circle`), `aria-checked="true"`, and `data-state="checked"` when selected.

Example (`ContextMenuRadioItem.inc`):

```cpp
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto level = use_state(String("medium"));
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-52 h-28 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click card")->attr("id", "card")),
          ContextMenuContent({.classes = "w-44"},
              ContextMenuRadioGroup({
                      .value = level.get().str(),
                      .on_value_change = [level](Str v) { level.set(String(v)); }},
                  ContextMenuRadioItem({.value = "low"}, "Low"),
                  ContextMenuRadioItem({.value = "medium"}, "Medium"),
                  ContextMenuRadioItem({.value = "high"}, "High"),
                  ContextMenuRadioItem({.value = "urgent", .disabled = true}, "Urgent")))));
}
```

Demonstrates `ContextMenuRadioItem` with four priority levels (`Low`, active `Medium`, `High`, and disabled `Urgent`) inside a `ContextMenuRadioGroup`. Selecting an enabled level updates `level` state and dismisses the menu automatically.

```cpp
template<typename... C> LibraryNode<detail::ContextMenuSub> ContextMenuSub(const MenuSubProps& p, C&&... children);
```

Context-menu alias forwarding directly to `MenuSub`. Nests a `ContextMenuSubTrigger` and `ContextMenuSubContent` inside a `ContextMenu`, inheriting context-menu slots and styles and closing automatically whenever the parent context menu closes.

Example (`ContextMenuSub.inc`):

```cpp
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-36 h-24 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click file")->attr("id", "file")),
          ContextMenuContent({.classes = "w-44"},
              ContextMenuItem({}, "Open"),
              ContextMenuSub({},
                  ContextMenuSubTrigger({}, "Add tag"),
                  ContextMenuSubContent({.classes = "w-40"},
                      ContextMenuItem({}, "Urgent"),
                      ContextMenuItem({}, "Review"),
                      ContextMenuItem({}, "Done"))))));
}
```

Nests a `ContextMenuSub` (`Add tag`) inside `ContextMenuContent` so hovering, clicking, or pressing ArrowRight on `Add tag` opens the `Urgent`, `Review`, and `Done` submenu beside the parent menu; selecting any tag closes both levels.

```cpp
template<typename... C> LibraryNode<detail::ContextMenuSubTrigger> ContextMenuSubTrigger(const MenuSubTriggerProps& p, C&&... children);
```

Context-menu alias forwarding directly to `MenuSubTrigger` with `data-slot="context-menu-sub-trigger"`. Appends the inline-end `ChevronRight` indicator and establishes the 300 ms pointer grace triangle toward its submenu content; note that its default class string omits `gap-2`, so pass `classes = "gap-2"` if placing a leading icon beside the label.

Example (`ContextMenuSubTrigger.inc`):

```cpp
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto starred = use_state(true);
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-36 h-24 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click doc")->attr("id", "doc")),
          ContextMenuContent({.classes = "w-44"},
              ContextMenuCheckboxItem({
                      .checked = starred.get(),
                      .on_checked_change = [starred](bool v) { starred.set(v); }},
                  "Starred"),
              ContextMenuSub({},
                  ContextMenuSubTrigger({.inset = true}, "Share"),
                  ContextMenuSubContent({.classes = "w-40"},
                      ContextMenuItem({}, "Copy link"),
                      ContextMenuItem({}, "Email"))),
              ContextMenuSub({},
                  ContextMenuSubTrigger({.inset = true, .disabled = true}, "Lock"),
                  ContextMenuSubContent({},
                      ContextMenuItem({}, "Read only"))))));
}
```

Shows an inset `ContextMenuSubTrigger` (`Share`) alongside a disabled inset `ContextMenuSubTrigger` (`Lock`). Both align with the `Starred` checkbox label through `ps-8`; hovering or pressing ArrowRight on `Share` opens `Copy link` and `Email`, while `Lock` ignores pointer hover and arrow keys.

```cpp
template<typename... C> LibraryNode<detail::ContextMenuSubContent> ContextMenuSubContent(const MenuSubContentProps& p, C&&... children);
```

Context-menu alias forwarding directly to `MenuSubContent` with `data-slot="context-menu-sub-content"`. Anchors beside its `ContextMenuSubTrigger` (`SideRight` in LTR, `SideLeft` in RTL) and closes back to the trigger on ArrowLeft (ArrowRight in RTL).

Example (`ContextMenuSubContent.inc`):

```cpp
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-36 h-24 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click image")->attr("id", "img")),
          ContextMenuContent({.classes = "w-44"},
              ContextMenuSub({},
                  ContextMenuSubTrigger({}, "Save as"),
                  ContextMenuSubContent({.classes = "w-44", .side_offset = 4},
                      ContextMenuItem({}, "PNG"),
                      ContextMenuItem({}, "SVG"),
                      ContextMenuItem({}, "JPEG"))))));
}
```

Configures `ContextMenuSubContent` with `.classes = "w-44"` and `.side_offset = 4`, so hovering or activating `Save as` opens three export formats (`PNG`, `SVG`, `JPEG`) 4 px beside the trigger inside a shadow-lg top-layer surface.

```cpp
template<typename... C> Node* ContextMenuLabel(const MenuLabelProps& p, C&&... children);
```

Plain builder (call directly without `component`) emitting a section heading `<div>` with `data-slot="context-menu-label"`, `text-foreground px-2 py-1.5 text-sm font-medium`, and optional `data-inset="true"` (`ps-8`) when `MenuLabelProps::inset` is `true`.

Example: `type_MenuLabelProps.inc`, above.

```cpp
template<typename... C> Node* ContextMenuGroup(const MenuPartProps& p, C&&... children);
```

Plain builder (call directly without `component`) wrapping related context-menu items in `<div role="group" data-slot="context-menu-group">` with optional `MenuPartProps::classes`, giving assistive technology logical section boundaries without extra visual spacing.

Example: `type_MenuPartProps.inc`, above.

```cpp
inline Node* ContextMenuSeparator(const MenuPartProps& p);
```

Plain builder (call directly without `component`) emitting `<div role="separator" aria-orientation="horizontal" data-slot="context-menu-separator">` styled with `bg-border -mx-1 my-1 h-px`, visually dividing sections of a `ContextMenuContent` from edge to edge.

Example (`ContextMenuSeparator.inc`):

```cpp
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-52 h-28 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click tab")->attr("id", "tab")),
          ContextMenuContent({.classes = "w-44"},
              ContextMenuItem({}, "Reload"),
              ContextMenuItem({}, "Duplicate"),
              ContextMenuSeparator({}),
              ContextMenuItem({.destructive = true}, "Close tab"))));
}
```

Divides `Reload` and `Duplicate` from destructive `Close tab` inside a `ContextMenuContent` using `ContextMenuSeparator`. The hairline rule spans across the menu padding using `-mx-1` to separate routine and destructive tab actions.

```cpp
template<typename... C> Node* ContextMenuShortcut(const MenuPartProps& p, C&&... children);
```

Plain builder (call directly without `component`) emitting a muted inline-end keyboard hint `<span>` (`data-slot="context-menu-shortcut"`, `ms-auto text-xs tracking-widest text-muted-foreground`). Place it after the item text inside a `ContextMenuItem`.

Example (`ContextMenuShortcut.inc`):

```cpp
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-52 h-28 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click pane")->attr("id", "pane")),
          ContextMenuContent({.classes = "w-48"},
              ContextMenuItem({}, "Back", ContextMenuShortcut({}, "Alt+Left")),
              ContextMenuItem({}, "Forward", ContextMenuShortcut({}, "Alt+Right")),
              ContextMenuItem({}, "Reload", ContextMenuShortcut({}, "Ctrl+R")))));
}
```

Pairs navigation actions (`Back`, `Forward`, `Reload`) with `ContextMenuShortcut` hints (`Alt+Left`, `Alt+Right`, `Ctrl+R`) aligned to the trailing edge of the context menu via `ms-auto` in muted extra-small tracked type.
