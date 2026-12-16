Popover menus anchored to a trigger button (`DropdownMenu`) or opened at the pointer on a context-menu action (`ContextMenu`). Both families share the same item, checkbox, radio, and submenu components (`MenuItem`, `MenuCheckboxItem`, `MenuRadioGroup`, `MenuRadioItem`, `MenuSub`, `MenuSubTrigger`, `MenuSubContent`), which read their visual styling and `data-slot` names from the enclosing menu context and fall back to the dropdown-menu style when rendered outside a menu root.

Every menu surface portals into the document top layer, traps or tracks focus through `ui/overlay.h`, supports arrow-key navigation, Home/End jumps, type-ahead character search (resetting after 1 second of idle typing), pointer-hover highlight, press-drag-release selection from a dropdown trigger, and a 300 ms safe-triangle grace area when moving the pointer from a submenu trigger into its submenu content. Call every menu component directly with its props and children. The examples below use `div`, `icon`, `use_state`, `Button` (`ButtonProps`, `ButtonVariant::Outline` from `ui/components/button.h`), `icons::Copy`, `icons::Download`, `icons::FolderOpen`, `icons::Link`, `icons::Mail`, `icons::Share`, `icons::Trash` (`ui/icons.h`), `overlay::AnchoredAlign`, `overlay::Controlled`, `overlay::Insets`, `Side`, `Event::prevent_default`, `String`, `Str`, and `log_info`.

## DropdownMenuProps

Root configuration for `DropdownMenu`:

- `open`: optional `overlay::Controlled<bool>` for controlled open state; leave unset for uncontrolled state.
- `default_open`: initial open state when uncontrolled (`false`).
- `on_open_change`: called with the next boolean state whenever the menu opens or closes.
- `modal`: when `true` (default), traps focus inside the menu content, marks the rest of the document inert while open, and suppresses focus-outside dismissal; set `false` for a non-modal menu that lets outside clicks pass through and dismiss on focus loss.

## MenuTriggerProps

Props for `DropdownMenuTrigger`:

- `classes`: utility classes merged onto the fallback `<button>` when the trigger does not wrap a single element child. When you pass one element child such as `Button`, the trigger clones that child (`asChild`) and preserves its own classes and `data-slot`.
- `disabled`: when `true`, disables the trigger button (`disabled`, `data-disabled=""`), blocks pointer and keyboard opening, and leaves the menu closed.

## type_DropdownMenuProps.inc alt="Actions outline button with an open dropdown menu listing Save, Duplicate, a horizontal separator, and a red Delete item" screen open="role=button:Actions" size=320x230

Builds a default `DropdownMenu` with an outline `Button` inside `DropdownMenuTrigger` and a `DropdownMenuContent` containing `Save`, `Duplicate`, a `DropdownMenuSeparator`, and a destructive `Delete` item. Choosing `Save` logs through `on_select` and closes the menu automatically.

## MenuContentCallbacks

Dismissal and focus callbacks carried by `MenuContentProps`, `ContextMenuContentProps`, and `MenuSubContentProps` in their `on` field:

- `on_close_auto_focus`: called before a root menu restores focus on close (to its trigger for `DropdownMenuContent`, or to the previously focused element for `ContextMenuContent`); call `e.prevent_default()` to keep focus elsewhere. Never called for `MenuSubContent`. When a non-modal menu or secondary press dismisses via outside interaction, `on_close_auto_focus` still fires, and automatic focus return is prevented afterward via `e.prevent_default()`.
- `on_escape_key_down`: called when Escape is pressed inside the menu; `e.prevent_default()` stops Escape from closing the menu tree.
- `on_pointer_down_outside`: called when a pointer press lands outside the menu layer; `e.prevent_default()` cancels dismissal.
- `on_focus_outside`: called when focus moves outside the menu layer. Modal menus automatically prevent default here; non-modal submenus close unless prevented or focused back on their trigger.
- `on_interact_outside`: called for either pointer-down or focus outside; `e.prevent_default()` cancels dismissal.

## type_MenuContentCallbacks.inc

Reads the `on_close_auto_focus` callback member from a `MenuContentCallbacks` struct without mounting UI. Pass a `MenuContentCallbacks` instance inside `MenuContentProps::on`, `ContextMenuContentProps::on`, or `MenuSubContentProps::on` to intercept Escape, outside interactions, or focus restoration on close.

## MenuContentProps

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

## MenuItemProps

Props shared by `MenuItem`, `DropdownMenuItem`, and `ContextMenuItem`:

- `classes`: utility classes merged after the item row styles (`flex`, `items-center`, `gap-2`, `rounded-sm`, `px-2`, `py-1.5`, `text-sm`, accent highlight on focus, 16 px muted icons).
- `inset`: when `true`, adds `data-inset="true"` (`ps-8`, 32 px inline-start padding) so the label aligns with checkbox and radio items in the same menu (`false` by default).
- `destructive`: when `true`, sets `data-variant="destructive"` to tint text, icons, and focus highlight with the theme's destructive color (`false` by default).
- `disabled`: when `true`, sets `aria-disabled="true"` and `data-disabled=""`, removes the row from focus and keyboard navigation, dims it to 50% opacity, and ignores selection (`false` by default).
- `on_select`: called with a `Click` event when the item is activated by click, release after trigger drag, Enter, or Space; call `e.prevent_default()` inside `on_select` to keep the menu open after activation.

## MenuCheckboxItemProps

Props shared by `MenuCheckboxItem`, `DropdownMenuCheckboxItem`, and `ContextMenuCheckboxItem`:

- `classes`: utility classes merged after the checkbox row styles (`ps-8` inline-start padding reserving space for the 14 px indicator box, `pe-2`, `py-1.5`, `text-sm`).
- `checked`: boolean checked state (`false` by default); draws a 16 px check icon and sets `aria-checked="true"`, `data-state="checked"` when `true` and not `indeterminate`.
- `indeterminate`: when `true`, overrides `checked` visually and semantically with a minus icon, `aria-checked="mixed"`, and `data-state="indeterminate"` (`false` by default).
- `disabled`: disables focus, highlight, and toggling (`false` by default).
- `on_checked_change`: called after `on_select` with `indeterminate || !checked` (so activating an indeterminate item proposes `true`).
- `on_select`: runs before `on_checked_change`; calling `e.prevent_default()` keeps the menu open while still firing `on_checked_change`.

## type_MenuCheckboxItemProps.inc alt="View button with an open dropdown menu containing checked Status bar, indeterminate Side panels with a minus icon, unchecked Minimap, and dimmed disabled Rulers" screen size=340x240

Renders `MenuCheckboxItem` inside an open `DropdownMenu` across all four states: checked (`Status bar`), indeterminate (`Side panels`), unchecked (`Minimap`), and disabled (`Rulers`). The stateful items call `e.prevent_default()` in `on_select` so toggling keeps the menu open.

## MenuRadioGroupProps

Props shared by `MenuRadioGroup`, `DropdownMenuRadioGroup`, and `ContextMenuRadioGroup`:

- `classes`: utility classes applied to the `role="group"` wrapper `<div>`.
- `value`: currently selected radio value; any descendant `MenuRadioItem` whose `value` matches displays a filled 8 px circle indicator.
- `on_value_change`: called with the chosen item's `Str` value after `on_select`. The passed `Str` is borrowed for the duration of the callback only, so copy it into a `String` (for example `[sort](Str v) { sort.set(String(v)); }`) before storing it.

## type_MenuRadioGroupProps.inc alt="Sort button with an open dropdown menu showing a radio group with a dot next to Last modified above Name and File size" screen size=340x230

Uses `MenuRadioGroup` inside an open `DropdownMenu` backed by `use_state(String("updated"))`. The `on_value_change` handler copies the borrowed `Str` into a new `String` so the selection persists across renders and updates the circular dot indicator immediately.

## MenuRadioItemProps

Props shared by `MenuRadioItem`, `DropdownMenuRadioItem`, and `ContextMenuRadioItem`:

- `classes`: utility classes merged after the radio row styles (`ps-8`, `pe-2`, `py-1.5`, `text-sm`, accent highlight on focus).
- `value`: string identifier compared against the enclosing `MenuRadioGroupProps::value` and passed to `on_value_change` when selected.
- `disabled`: prevents focus, keyboard navigation, and selection while dimming the row (`false` by default).
- `on_select`: runs before the group's `on_value_change`; call `e.prevent_default()` to keep the menu open after changing selection.

## type_MenuRadioItemProps.inc alt="Density button with an open dropdown menu showing Comfortable selected with a dot, Compact unselected, and Touch dimmed and disabled" screen size=340x230

Shows three `MenuRadioItem` rows inside `MenuRadioGroup`: active `Comfortable`, selectable `Compact`, and disabled `Touch`. Disabled radio items carry `data-disabled=""` and `aria-disabled="true"`, are skipped by Up/Down arrow navigation, and cannot change the group's value.

## MenuLabelProps

Props shared by `DropdownMenuLabel` and `ContextMenuLabel`:

- `classes`: utility classes merged after the label styles (`px-2`, `py-1.5`, `text-sm`, `font-medium`; `ContextMenuLabel` also sets `text-foreground`).
- `inset`: when `true`, sets `data-inset="true"` (`ps-8`) so the heading lines up with checkbox, radio, or inset menu items (`false` by default).

## type_MenuLabelProps.inc alt="Dashed Right-click here target box with an open context menu showing a Document label above Rename, a separator, an indented Display label, and checked Show outline" screen right-click="#label-area" size=420x250

Demonstrates `MenuLabelProps` on `ContextMenuLabel` in both standard (`Document`) and inset (`Display`, `.inset = true`) alignments. Setting `inset` adds `ps-8` so section headers line up with the text column of checkbox and radio rows below them.

## MenuPartProps

Minimal class-override props shared by structural helpers (`DropdownMenuGroup`, `DropdownMenuSeparator`, `DropdownMenuShortcut`, `ContextMenuGroup`, `ContextMenuSeparator`, `ContextMenuShortcut`):

- `classes`: utility classes merged after the part's built-in styles (or applied directly on `Group`, which has no default classes).

## type_MenuPartProps.inc alt="Dashed Right-click here target box with an open context menu grouping Cut and Copy above a separator and Paste, each with right-aligned Ctrl+X, Ctrl+C, and Ctrl+V shortcuts" screen right-click="#group-area" size=420x240

Combines `ContextMenuGroup`, `ContextMenuSeparator`, and `ContextMenuShortcut` using `MenuPartProps`. Shortcuts sit at the inline end (`ms-auto`) in muted extra-small tracked text alongside their action labels while the group wraps `Cut` and `Copy` under `role="group"`.

## MenuSubProps

Root configuration for `MenuSub`, `DropdownMenuSub`, and `ContextMenuSub`:

- `open`: optional `overlay::Controlled<bool>` for controlled submenu visibility.
- `default_open`: initial open state when uncontrolled (`false`). Note that `MenuSub` automatically closes whenever its parent menu closes (`use_effect` watching parent open state).
- `on_open_change`: notified with the next boolean state whenever the submenu opens or closes.

## type_MenuSubProps.inc alt="File button with an open dropdown menu listing Save, highlighted Export with a right chevron, and Print, plus an open Export submenu to the right showing PDF, Markdown, and Plain text" screen open="role=menuitem:Export" size=460x240

Controls a nested `MenuSub` inside a `DropdownMenu` with `open` and `on_open_change` so both levels appear side by side when `Export` opens. Selecting `PDF`, `Markdown`, or `Plain text` closes the entire menu tree at once.

## MenuSubTriggerProps

Props shared by `MenuSubTrigger`, `DropdownMenuSubTrigger`, and `ContextMenuSubTrigger`:

- `classes`: utility classes merged after the sub-trigger row styles (highlights on focus and while `data-state="open"`, and automatically appends a 16 px `ChevronRight` icon that rotates in RTL). Note that `ContextMenuSubTrigger` omits the default `gap-2` present on `DropdownMenuSubTrigger`.
- `inset`: when `true`, adds `data-inset="true"` (`ps-8`) to align with checkbox and radio items (`false` by default).
- `disabled`: sets `data-disabled=""` and `aria-disabled="true"`, preventing focus, hover-open, click, and arrow-key opening (`false` by default). Neither `kDropdownMenuSubTrigger` nor `kContextMenuSubTrigger` includes `data-[disabled]:opacity-50`, so disabled sub-triggers render at full opacity unless the caller passes `data-[disabled]:opacity-50` in `classes`.

## type_MenuSubTriggerProps.inc alt="Share button with an open dropdown menu showing checked Public link, an indented Invite submenu trigger with its submenu open showing Email and Copy link, and a disabled Transfer trigger" screen open="role=menuitem:Invite" size=460x240

Pairs an inset `MenuSubTrigger` (`Invite`) with a disabled `MenuSubTrigger` (`Transfer`) below a checkbox item. Inset padding adds `ps-8` so both sub-triggers align with the `Public link` text rather than its check icon, while `Transfer` ignores hover and arrow keys.

## MenuSubContentProps

Positioning, loop, and callback configuration for `MenuSubContent`, `DropdownMenuSubContent`, and `ContextMenuSubContent`:

- `classes`: utility classes merged after the submenu popover surface (`min-w-[8rem]`, `rounded-md`, `border`, `bg-popover`, `p-1`, `text-popover-foreground`, `shadow-lg`, `overflow-hidden`). Submenu placement is fixed to `SideRight` in LTR and `SideLeft` in RTL.
- `align`: cross-axis alignment against the sub-trigger (`overlay::AnchoredAlign::Start` by default).
- `side_offset`: gap in pixels between parent menu and submenu (`0` by default).
- `align_offset`: cross-axis offset in pixels (`0` by default).
- `avoid_collisions`: flips or shifts when near viewport edges (`true` by default).
- `collision_padding`: `overlay::Insets` from viewport edges.
- `loop`: wraps Up/Down arrow navigation inside the submenu (`false` by default).
- `on`: `MenuContentCallbacks` for Escape and outside interaction (`on_close_auto_focus` is ignored on submenus).

## type_MenuSubContentProps.inc alt="Insert button with an open dropdown menu listing Heading and Block, with an offset submenu to the right displaying Table, Code block, and Callout" screen open="role=menuitem:Block" size=480x250

Configures `MenuSubContentProps` with `.classes = "w-44"`, `.side_offset = 4`, and `.loop = true`. Pressing ArrowRight (or ArrowLeft in RTL) opens and enters the submenu, pressing Up/Down wraps between `Table` and `Callout`, and ArrowLeft closes back to `Block`.

## ContextMenuProps

Root configuration for `ContextMenu`:

- `on_open_change`: called with the next boolean open state when the context menu opens or closes. Unlike `DropdownMenu`, `ContextMenu` is always uncontrolled and opens only on a `ContextMenu` event (secondary click, Menu key, or Shift+F10).
- `modal`: when `true` (default), traps focus inside the menu and marks the background inert; a fresh secondary click inside the enabled trigger while open repositions the menu at the new pointer coordinates without dismissing it.

## type_ContextMenuProps.inc alt="Dashed Right-click canvas box with a modal context menu opened at its center showing Inspect, Copy path, a separator, and a red Clear item" screen right-click="#canvas" size=440x250

Mounts a modal `ContextMenu` over a dashed canvas target. Secondary-clicking the target dispatches `EventType::ContextMenu`, placing `ContextMenuContent` at the click coordinates with `Inspect`, `Copy path`, a separator, and destructive `Clear` while trapping focus inside the menu layer.

## ContextMenuTriggerProps

Props for `ContextMenuTrigger`:

- `classes`: utility classes applied to the fallback `<span>` wrapper when the trigger does not wrap a single element child. When wrapping one element child, `ContextMenuTrigger` clones that element (`asChild`) and leaves its classes intact.
- `disabled`: when `true`, sets `data-disabled=""` and ignores `EventType::ContextMenu` so right-clicking does not open the menu (`false` by default).

## type_ContextMenuTriggerProps.inc alt="Two dashed boxes side by side labeled Active note and dimmed Locked note, with a context menu open over Active note showing Rename, Pin note, and Archive" screen right-click="#note-card" size=440x250

Shows two `ContextMenuTrigger` targets side by side: an enabled `Active note` box whose cloned `<div>` opens its menu on right-click, and a `.disabled = true` `Locked note` box that refuses context-menu events.

## ContextMenuContentProps

Positioning, loop, and callback configuration for `ContextMenuContent`:

- `classes`: utility classes merged after the popover surface (`min-w-[8rem]`, `rounded-md`, `border`, `bg-popover`, `p-1`, `shadow-md`).
- `side`: preferred side relative to the zero-size anchor point at the pointer (`SideRight` by default; `align` is fixed to `Start` and `side_offset` is fixed to `2` px).
- `align_offset`: vertical (or cross-axis) pixel offset from the pointer (`0` by default).
- `avoid_collisions`: flips or shifts inside the viewport when the pointer is near an edge (`true` by default).
- `collision_padding`: `overlay::Insets` keeping the menu away from viewport edges.
- `loop`: wraps Up/Down keyboard navigation (`false` by default).
- `on`: `MenuContentCallbacks` for Escape, outside interaction, and close focus restoration.

## type_ContextMenuContentProps.inc alt="Dashed Right-click preview box with a wider context menu shifted slightly upward showing Open, Reload, a separator, and View source" screen right-click="#preview" size=440x250

Passes `.classes = "w-48"`, `.side = SideRight`, `.align_offset = -4`, and `.loop = true` to `ContextMenuContent`. Because `align` is fixed to `Start` with a 2 px side offset, the menu opens directly beside the pointer click.

## MenuItem

Shared interactive menu item (`role="menuitem"`, `tabIndex="-1"`). Reads its visual styling and `data-slot` (`dropdown-menu-item` or `context-menu-item`) from the enclosing menu content context. Hovering focuses the row, leaving returns focus to the content container, and activating via click, pointer release after a trigger press-drag, Enter, or Space runs `on_select` and closes the entire menu tree unless `e.prevent_default()` is called.

## MenuItem.inc alt="Edit button with an open dropdown menu showing Copy with a copy icon, indented Select all, dimmed disabled Redo, a separator, and red Delete with a trash icon" screen size=340x260

Displays `MenuItem` in all four configurations inside a `DropdownMenu`: default with a leading 16 px icon (`Copy`), `.inset = true` (`Select all`), `.disabled = true` (`Redo`), and `.destructive = true` with a trash icon (`Delete`).

## MenuCheckboxItem

Shared toggleable menu item (`role="menuitemcheckbox"`, `tabIndex="-1"`). Renders an inline-start 14 px indicator slot showing a check icon when `checked`, a minus icon when `indeterminate`, or empty space when unchecked, and mirrors state in `aria-checked` (`true`, `false`, or `mixed`) and `data-state` (`checked`, `unchecked`, or `indeterminate`). Activation runs `on_select`, then `on_checked_change(indeterminate || !checked)`, then closes the menu tree unless `on_select` calls `e.prevent_default()`.

## MenuRadioGroup

Shared radio group container (`role="group"`) providing `value` and `on_value_change` over context to descendant `MenuRadioItem` (or `DropdownMenuRadioItem` / `ContextMenuRadioItem`) rows. Inherits `data-slot` (`dropdown-menu-radio-group` or `context-menu-radio-group`) from the enclosing menu.

## MenuRadioItem

Shared mutually exclusive menu item (`role="menuitemradio"`, `tabIndex="-1"`). Compares `p.value` against the enclosing `MenuRadioGroup`'s `value`, rendering a filled 8 px circle indicator (`icons::Circle`) and `aria-checked="true"`, `data-state="checked"` when selected. Activating runs `on_select`, invokes the group's `on_value_change(p.value)`, and closes the menu tree unless `on_select` prevents default.

## MenuSub

Shared submenu provider connecting a `MenuSubTrigger` and `MenuSubContent` to their parent menu level. Inherits the parent's dropdown or context styling and root close handle, automatically resets to closed whenever its parent closes, and allows controlled or uncontrolled open state through `MenuSubProps`.

## MenuSubTrigger

Shared submenu trigger row (`role="menuitem"`, `aria-haspopup="menu"`, `aria-expanded`, `aria-controls`). Appends an inline-end `ChevronRight` icon (rotated in RTL). Opens its `MenuSubContent` after a 100 ms pointer hover delay, on click, or on Enter, Space, or ArrowRight (ArrowLeft in RTL). Leaving the trigger while the submenu is open creates a 5-point convex-hull grace polygon toward the submenu content for 300 ms so diagonal pointer movement into the submenu does not prematurely close it.

## MenuSubContent

Shared submenu surface (`role="menu"`, `aria-orientation="vertical"`) portaled into the top layer beside its `MenuSubTrigger` (`SideRight` in LTR, `SideLeft` in RTL). Pressing ArrowLeft (ArrowRight in RTL) closes the submenu and returns focus to its trigger; pressing Escape closes the entire menu tree. Pointer-opened submenus leave focus on the trigger until the user moves into the submenu or presses a key.

## DropdownMenu

Root provider for a trigger-anchored dropdown menu. Manages controlled or uncontrolled `open` state via `DropdownMenuProps`, generates unique trigger and content IDs for `aria-controls` and `aria-labelledby`, and coordinates modal focus trapping and dismissal across all nested submenus.

## DropdownMenuTrigger

Trigger control for `DropdownMenu` (`aria-haspopup="menu"`, `aria-expanded`, `aria-controls`, `data-state="open"|"closed"`). Clones a single element child (`asChild`, preserving its `Button` styling and `data-slot`) or renders a fallback `<button type="button">` with `p.classes`. Toggles on primary pointer press (excluding Ctrl+click) and supports press-drag-release onto a menu item; opens via Enter, Space, or ArrowDown when focused.

## DropdownMenuContent

Anchored top-layer menu surface (`role="menu"`, `aria-orientation="vertical"`, `data-slot="dropdown-menu-content"`) for `DropdownMenu`. Unmounts completely when closed and its exit animation finishes. Opening by keyboard focuses the first enabled item; opening by pointer focuses the content container (`tabIndex="-1"`). Supports Up/Down/Home/End navigation, type-ahead prefix matching, Escape dismissal, and outside-click dismissal.

## DropdownMenuItem

Dropdown-menu alias forwarding directly to `MenuItem` with `data-slot="dropdown-menu-item"` inherited from `DropdownMenu`. Supports leading icons, `inset` alignment, `disabled` rows, `destructive` styling, and `on_select` with optional `e.prevent_default()` to keep the menu open after selection.

## DropdownMenuCheckboxItem

Dropdown-menu alias forwarding directly to `MenuCheckboxItem` with `data-slot="dropdown-menu-checkbox-item"`. Pair with `use_state<bool>` and call `e.prevent_default()` in `on_select` when users should toggle multiple checkboxes before dismissing the menu.

## DropdownMenuCheckboxItem.inc alt="Columns button with an open dropdown menu listing checked Author, checked Updated, and unchecked Tags checkbox items" screen size=340x230

Renders three stateful `DropdownMenuCheckboxItem` rows (`Author`, `Updated`, `Tags`) inside a `DropdownMenu`. Each item updates its boolean state in `on_checked_change` and prevents default in `on_select` so the user can toggle several columns in one pass.

## DropdownMenuRadioGroup

Dropdown-menu alias forwarding directly to `MenuRadioGroup` with `data-slot="dropdown-menu-radio-group"`. Wraps a set of `DropdownMenuRadioItem` options in a semantic `role="group"` container and reports selection changes through `on_value_change` with a borrowed `Str`.

## DropdownMenuRadioGroup.inc alt="Appearance button with an open dropdown menu showing Light, Dark, and selected System with a dot indicator" screen size=340x230

Groups three appearance choices (`Light`, `Dark`, `System`) inside `DropdownMenuRadioGroup`, storing the active choice in `String` state and copying the borrowed `Str` argument inside `on_value_change` so the active dot moves reliably on selection.

## DropdownMenuRadioItem

Dropdown-menu alias forwarding directly to `MenuRadioItem` with `data-slot="dropdown-menu-radio-item"`. Displays an 8 px dot indicator (`icons::Circle`) and `aria-checked="true"` when its `value` matches the enclosing `DropdownMenuRadioGroup`'s `value`.

## DropdownMenuRadioItem.inc alt="Zoom button with an open dropdown menu listing 75%, selected 100% with a dot, 125%, and dimmed disabled 200%" screen size=340x240

Shows four `DropdownMenuRadioItem` percentages (`75%`, `100%`, `125%`, and disabled `200%`) inside a `DropdownMenuRadioGroup`. The active `100%` entry carries `aria-checked="true"` and the circular dot marker while `200%` is skipped by keyboard navigation.

## DropdownMenuSub

Dropdown-menu alias forwarding directly to `MenuSub`. Wrap a `DropdownMenuSubTrigger` and `DropdownMenuSubContent` inside `DropdownMenuSub` to nest secondary actions cleanly beside the parent menu, closing automatically whenever the parent dropdown closes.

## DropdownMenuSub.inc alt="Move button with an open dropdown menu listing Pin to top and Folders, with an open Folders submenu to the right showing Inbox, Projects, and Archive" screen open="role=menuitem:Folders" size=460x240

Nests a `DropdownMenuSub` (`Folders`) inside a `DropdownMenu` so activating the `Folders` sub-trigger opens the submenu beside the parent menu showing `Inbox`, `Projects`, and `Archive`. Choosing any folder item dismisses both menu levels.

## DropdownMenuSubTrigger

Dropdown-menu alias forwarding directly to `MenuSubTrigger` with `data-slot="dropdown-menu-sub-trigger"` and `gap-2` spacing between leading icons, text, and the automatic trailing `ChevronRight` icon that rotates in right-to-left layouts.

## DropdownMenuSubTrigger.inc alt="Tools button with an open dropdown menu showing Send to with a share icon and chevron opening an Email and Copy link submenu, above Download" screen open="role=menuitem:Send to" size=460x240

Places a leading `icons::Share` inside `DropdownMenuSubTrigger` (`Send to`) alongside a sibling `Download` item, opening a submenu of icon-labeled destinations (`Email`, `Copy link`) while inheriting `gap-2` icon spacing automatically.

## DropdownMenuSubContent

Dropdown-menu alias forwarding directly to `MenuSubContent` with `data-slot="dropdown-menu-sub-content"`. Anchors to the inline end of its `DropdownMenuSubTrigger` (`SideRight` in LTR, `SideLeft` in RTL) and inherits the root menu's dismissal handle.

## DropdownMenuSubContent.inc alt="Format button with an open dropdown menu showing Turn into and an adjacent submenu listing Heading, Bullet list, and Quote" screen open="role=menuitem:Turn into" size=460x240

Sizes a `DropdownMenuSubContent` to `w-44` with a 2 px `side_offset` from its `Turn into` sub-trigger, displaying three block conversion actions (`Heading`, `Bullet list`, `Quote`) inside a top-layer popover surface with `shadow-lg`.

## DropdownMenuLabel

Plain builder (call directly without `component`) emitting a non-interactive section heading `<div>` with `data-slot="dropdown-menu-label"`, `px-2 py-1.5 text-sm font-medium`, and optional `data-inset="true"` (`ps-8`) when `MenuLabelProps::inset` is `true`.

## DropdownMenuLabel.inc alt="Account button with an open dropdown menu showing Workspace heading above Settings and Members, a separator, an inset Alerts heading, and checked Mentions" screen size=340x270

Combines a flush `DropdownMenuLabel` (`Workspace`) over plain items with an `.inset = true` `DropdownMenuLabel` (`Alerts`) over a `DropdownMenuCheckboxItem` so headings stay vertically aligned with the labels of their section rows.

## DropdownMenuGroup

Plain builder (call directly without `component`) wrapping related dropdown items in `<div role="group" data-slot="dropdown-menu-group">` with optional `MenuPartProps::classes`. Groups convey semantic boundaries to assistive technology without adding visual chrome on their own.

## DropdownMenuGroup.inc alt="File button with an open dropdown menu grouping New and Open above a horizontal separator and Export and Print below it" screen size=340x250

Splits four file actions into two semantic `DropdownMenuGroup` containers (`New`/`Open` and `Export`/`Print`) divided visually by a `DropdownMenuSeparator`, exposing both sections as distinct `role="group"` blocks to assistive technology.

## DropdownMenuSeparator

Plain builder emitting `<div role="separator" aria-orientation="horizontal" data-slot="dropdown-menu-separator">` styled with `bg-border -mx-1 my-1 h-px`, stretching 4 px into the menu's horizontal padding to span from border to border.

## DropdownMenuSeparator.inc alt="Page button with an open dropdown menu showing Rename and Duplicate above a hairline separator and a red Delete item" screen size=340x240

Places `DropdownMenuSeparator` between routine actions (`Rename`, `Duplicate`) and a destructive action (`Delete`) inside a `DropdownMenuContent`. The negative horizontal margin (`-mx-1`) extends the 1 px border line across the full popover width.

## DropdownMenuShortcut

Plain builder (call directly without `component`) emitting a muted inline-end hint `<span>` (`data-slot="dropdown-menu-shortcut"`, `ms-auto text-xs tracking-widest text-muted-foreground`). Place it as the last child of a `DropdownMenuItem`; it is purely visual and does not bind keyboard shortcuts.

## DropdownMenuShortcut.inc alt="Commands button with an open dropdown menu showing Save, Find, and Print paired with right-aligned Ctrl+S, Ctrl+F, and Ctrl+P hints" screen size=340x230

Appends `DropdownMenuShortcut` hints (`Ctrl+S`, `Ctrl+F`, `Ctrl+P`) inside three `DropdownMenuItem` rows. The `ms-auto` utility pushes every hint flush to the trailing edge regardless of label width, keeping shortcut columns cleanly aligned.

## ContextMenu

Root provider for a pointer-anchored context menu. Tracks uncontrolled open state and a zero-size `Rect` anchor updated on every `EventType::ContextMenu` event (secondary mouse button, Menu key, or Shift+F10), and propagates context-menu styles and `data-slot` names to all nested items and submenus.

## ContextMenuTrigger

Target wrapper for `ContextMenu` (`data-slot="context-menu-trigger"` unless cloned child sets its own slot). Clones a single element child (`asChild`) or wraps children in a `<span>`. On `EventType::ContextMenu` (when not disabled), prevents the default event, records the pointer coordinates, and opens `ContextMenuContent` at that point.

## ContextMenuContent

Pointer-anchored top-layer menu surface (`role="menu"`, `aria-orientation="vertical"`, `data-slot="context-menu-content"`) for `ContextMenu`. Anchors to the recorded pointer coordinates with `SideRight`, `AnchoredAlign::Start`, and a 2 px side offset, flipping automatically when near viewport edges. While modal and open, a second right-click inside the enabled trigger repositions the menu without dismissing it.

## ContextMenuItem

Context-menu alias forwarding directly to `MenuItem` with `data-slot="context-menu-item"` inherited from `ContextMenu`. Supports leading 16 px icons, `inset` alignment, `disabled` rows, `destructive` red tinting, and `on_select` activation callbacks.

## ContextMenuItem.inc alt="Dashed Right-click row box with an open context menu showing Open with a folder icon, indented Pin, dimmed disabled Restore, a separator, and red Remove with a trash icon" screen right-click="#row" size=440x260

Shows `ContextMenuItem` across default icon (`Open`), inset (`Pin`), disabled (`Restore`), and destructive icon (`Remove`) states inside a `ContextMenu`. Clicking any enabled row runs `on_select` and dismisses the menu unless default is prevented.

## ContextMenuCheckboxItem

Context-menu alias forwarding directly to `MenuCheckboxItem` with `data-slot="context-menu-checkbox-item"`. Supports `checked`, `indeterminate`, `disabled`, `on_checked_change`, and `on_select`, displaying a check or minus icon inside the leading 14 px indicator box.

## ContextMenuCheckboxItem.inc alt="Dashed Right-click editor box with an open context menu listing checked Word wrap, checked Line numbers, and unchecked Whitespace" screen right-click="#editor" size=440x240

Displays three stateful `ContextMenuCheckboxItem` toggles (`Word wrap`, `Line numbers`, `Whitespace`) that call `e.prevent_default()` in `on_select` so multiple editor toggles can be changed in sequence without reopening the context menu.

## ContextMenuRadioGroup

Context-menu alias forwarding directly to `MenuRadioGroup` with `data-slot="context-menu-radio-group"`. Wraps a set of `ContextMenuRadioItem` entries under `role="group"`, holds the active `value`, and notifies `on_value_change` when selection changes.

## ContextMenuRadioGroup.inc alt="Dashed Right-click list box with an open context menu showing a radio group with Date selected by a dot above Title and Priority" screen right-click="#list" size=440x240

Provides a three-option `ContextMenuRadioGroup` (`Date`, `Title`, `Priority`) backed by `String` state so secondary-clicking the list lets the user switch sort order while copying the borrowed `Str` into persistent state.

## ContextMenuRadioItem

Context-menu alias forwarding directly to `MenuRadioItem` with `data-slot="context-menu-radio-item"`. Marks the matching item with an 8 px filled circle indicator (`icons::Circle`), `aria-checked="true"`, and `data-state="checked"` when selected.

## ContextMenuRadioItem.inc alt="Dashed Right-click card box with an open context menu listing Low, selected Medium with a dot, High, and dimmed disabled Urgent" screen right-click="#card" size=440x250

Demonstrates `ContextMenuRadioItem` with four priority levels (`Low`, active `Medium`, `High`, and disabled `Urgent`) inside a `ContextMenuRadioGroup`. Selecting an enabled level updates `level` state and dismisses the menu automatically.

## ContextMenuSub

Context-menu alias forwarding directly to `MenuSub`. Nests a `ContextMenuSubTrigger` and `ContextMenuSubContent` inside a `ContextMenu`, inheriting context-menu slots and styles and closing automatically whenever the parent context menu closes.

## ContextMenuSub.inc alt="Dashed Right-click file box with an open context menu listing Open and Add tag with a right-pointing submenu chevron" screen right-click="#file" size=420x240

Nests a `ContextMenuSub` (`Add tag`) inside `ContextMenuContent` so hovering, clicking, or pressing ArrowRight on `Add tag` opens the `Urgent`, `Review`, and `Done` submenu beside the parent menu; selecting any tag closes both levels.

## ContextMenuSubTrigger

Context-menu alias forwarding directly to `MenuSubTrigger` with `data-slot="context-menu-sub-trigger"`. Appends the inline-end `ChevronRight` indicator and establishes the 300 ms pointer grace triangle toward its submenu content; note that its default class string omits `gap-2`, so pass `classes = "gap-2"` if placing a leading icon beside the label.

## ContextMenuSubTrigger.inc alt="Dashed Right-click doc box with an open context menu showing checked Starred, an indented Share submenu trigger with a chevron, and a disabled Lock submenu trigger" screen right-click="#doc" size=420x240

Shows an inset `ContextMenuSubTrigger` (`Share`) alongside a disabled inset `ContextMenuSubTrigger` (`Lock`). Both align with the `Starred` checkbox label through `ps-8`; hovering or pressing ArrowRight on `Share` opens `Copy link` and `Email`, while `Lock` ignores pointer hover and arrow keys.

## ContextMenuSubContent

Context-menu alias forwarding directly to `MenuSubContent` with `data-slot="context-menu-sub-content"`. Anchors beside its `ContextMenuSubTrigger` (`SideRight` in LTR, `SideLeft` in RTL) and closes back to the trigger on ArrowLeft (ArrowRight in RTL).

## ContextMenuSubContent.inc alt="Dashed Right-click image box with an open context menu showing a Save as submenu trigger with a right chevron" screen right-click="#img" size=420x240

Configures `ContextMenuSubContent` with `.classes = "w-44"` and `.side_offset = 4`, so hovering or activating `Save as` opens three export formats (`PNG`, `SVG`, `JPEG`) 4 px beside the trigger inside a shadow-lg top-layer surface.

## ContextMenuLabel

Plain builder (call directly without `component`) emitting a section heading `<div>` with `data-slot="context-menu-label"`, `text-foreground px-2 py-1.5 text-sm font-medium`, and optional `data-inset="true"` (`ps-8`) when `MenuLabelProps::inset` is `true`.

## ContextMenuGroup

Plain builder (call directly without `component`) wrapping related context-menu items in `<div role="group" data-slot="context-menu-group">` with optional `MenuPartProps::classes`, giving assistive technology logical section boundaries without extra visual spacing.

## ContextMenuSeparator

Plain builder (call directly without `component`) emitting `<div role="separator" aria-orientation="horizontal" data-slot="context-menu-separator">` styled with `bg-border -mx-1 my-1 h-px`, visually dividing sections of a `ContextMenuContent` from edge to edge.

## ContextMenuSeparator.inc alt="Dashed Right-click tab box with an open context menu listing Reload and Duplicate above a horizontal separator and a red Close tab item" screen right-click="#tab" size=440x240

Divides `Reload` and `Duplicate` from destructive `Close tab` inside a `ContextMenuContent` using `ContextMenuSeparator`. The hairline rule spans across the menu padding using `-mx-1` to separate routine and destructive tab actions.

## ContextMenuShortcut

Plain builder (call directly without `component`) emitting a muted inline-end keyboard hint `<span>` (`data-slot="context-menu-shortcut"`, `ms-auto text-xs tracking-widest text-muted-foreground`). Place it after the item text inside a `ContextMenuItem`.

## ContextMenuShortcut.inc alt="Dashed Right-click pane box with an open context menu listing Back, Forward, and Reload with right-aligned Alt+Left, Alt+Right, and Ctrl+R shortcuts" screen right-click="#pane" size=440x240

Pairs navigation actions (`Back`, `Forward`, `Reload`) with `ContextMenuShortcut` hints (`Alt+Left`, `Alt+Right`, `Ctrl+R`) aligned to the trailing edge of the context menu via `ms-auto` in muted extra-small tracked type.
