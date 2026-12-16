# `ui/components/popover.h`

Anchored floating dialog panel rendered in a top-layer portal (`ui/overlay.h`).

`Popover` coordinates open state (either internal via `default_open` or caller-owned via `open` and `on_open_change`), `PopoverTrigger` toggles it, `PopoverContent` anchors to the trigger (or to `PopoverAnchor` when mounted) with collision flipping and shifting, and `PopoverClose` dismisses it. `PopoverHeader`, `PopoverTitle`, and `PopoverDescription` provide consistent typography inside the panel.

Opening moves focus to the first tabbable descendant inside `PopoverContent` (or to the content container itself), Tab cycles inside (`loop = true`), and closing returns focus to `PopoverTrigger` unless dismissed by outside interaction (or an outside secondary press when `modal = true`). Escape or outside pointer/focus interaction closes the panel, while pressing `PopoverTrigger` toggles it. By default `modal` is `false`, so the underlying page stays interactive; setting `modal = true` marks the page inert and traps focus. `PopoverContent` uses `use_presence` so it remains mounted with `data-state="closed"` until its `animate-out` exit animation finishes.

Call every popover part directly without `component`: stateful parts (`Popover`, `PopoverTrigger`, `PopoverAnchor`, `PopoverClose`, and `PopoverContent`) mount themselves via `LibraryComponent`, and `PopoverHeader`, `PopoverTitle`, and `PopoverDescription` are plain template builders. The examples below also use `div`, `txt`, `Button`, `ButtonVariant`, `ButtonSize`, `SideBottom`, and `overlay::AnchoredAlign`.

```cpp
struct PopoverProps {
  overlay::Controlled<bool> open;
  bool default_open = false;
  Fn<void(bool open)> on_open_change;
  bool modal = false;
};
```

Root configuration for `Popover`:

- `open`: `overlay::Controlled<bool>` (unset by default). When set, the parent owns the open state and clicks or dismissal call `on_open_change` without mutating internal state.
- `default_open`: initial open state when `open` is unset (`false` by default).
- `on_open_change`: `Fn<void(bool open)>` invoked whenever the open state changes or a controlled popover requests a different value.
- `modal`: when `false` (default), the rest of the page stays interactive and Tab loops only while focus is inside the panel; when `true`, elements below the portal layer become inert (ignoring pointer, focus, and wheel events) and focus is trapped inside `PopoverContent`.

```cpp
struct PopoverPartProps {
  Str classes;
};
```

Shared props for `PopoverTrigger`, `PopoverAnchor`, `PopoverClose`, `PopoverHeader`, `PopoverTitle`, and `PopoverDescription`:

- `classes`: utility classes merged after the default classes on `PopoverHeader`, `PopoverTitle`, and `PopoverDescription`, or applied to the fallback wrapper element (`<button type="button">` for `PopoverTrigger` and `PopoverClose`; `<div>` for `PopoverAnchor`) when the component receives text or multiple children. When `PopoverTrigger`, `PopoverAnchor`, or `PopoverClose` wraps a single non-text element child, that element is cloned directly without merging `classes`, and its existing `data-slot` (if any) is preserved.

```cpp
struct PopoverContentProps {
  Str classes;
  Side side = SideBottom;
  overlay::AnchoredAlign align = overlay::AnchoredAlign::Center;
  f32 side_offset = 4;
  f32 align_offset = 0;
  bool avoid_collisions = true;
  overlay::Insets collision_padding;
  bool sticky_always = false;
  bool hide_when_detached = false;
  Fn<void(Event&)> on_open_auto_focus;
  Fn<void(Event&)> on_close_auto_focus;
  Fn<void(Event&)> on_escape_key_down;
  Fn<void(Event&)> on_pointer_down_outside;
  Fn<void(Event&)> on_focus_outside;
  Fn<void(Event&)> on_interact_outside;
};
```

Placement, collision, and dismissal callbacks for `PopoverContent`:

- `classes`: utility classes merged after `kPopoverContent` (`w-72 rounded-md border bg-popover p-4 text-popover-foreground shadow-md`, with open `animate-in` / `fade-in-0` / `zoom-in-95` / side slide-in classes and closed `animate-out` / `fade-out-0` / `zoom-out-95` classes).
- `side`: preferred side of the anchor (`SideBottom` by default).
- `align`: alignment along the anchor edge (`overlay::AnchoredAlign::Center` by default).
- `side_offset`: gap in px between the anchor and the panel (`4` by default).
- `align_offset`: shift in px along the alignment axis (`0` by default).
- `avoid_collisions`: flips or shifts the panel to stay inside the viewport (`true` by default).
- `collision_padding`: `overlay::Insets` viewport margin in px (`0` on all sides by default).
- `sticky_always`: when `true`, shifts the panel into view even past the anchor's bounds (`false` by default).
- `hide_when_detached`: when `true`, hides the panel while the anchor is scrolled or clipped out of view (`false` by default).
- `on_open_auto_focus`: runs before initial focus moves into `PopoverContent`; call `e.prevent_default()` to keep focus where it is.
- `on_close_auto_focus`: runs before focus returns to `PopoverTrigger` on close; call `e.prevent_default()` to suppress returning focus. It still runs on outside dismissal (non-modal) or outside secondary press (modal), after which automatic focus return is prevented.
- `on_escape_key_down`: runs on Escape before dismissal; call `e.prevent_default()` to keep the popover open.
- `on_pointer_down_outside`: runs on a pointer press outside the layer; call `e.prevent_default()` to prevent dismissal.
- `on_focus_outside`: runs when focus moves outside the layer; in modal mode `e.prevent_default()` is called automatically after the callback so the focus scope keeps focus inside.
- `on_interact_outside`: runs on outside pointer press or outside focus; in non-modal mode presses within `PopoverTrigger` have `e.prevent_default()` called so the trigger toggles the panel cleanly, and focus leaving after an outside pointer press is suppressed from double-firing.

```cpp
template<typename... C> LibraryNode<detail::Popover> Popover(const PopoverProps& p, C&&... children);
```

Context provider (`Popover({...}, ...)`) rendering no wrapper element of its own. Manages controllable open state, generates the shared `content_id` pairing `PopoverTrigger`'s `aria-controls` with `PopoverContent`'s `id`, and tracks whether a `PopoverAnchor` is currently mounted.

```cpp
template<typename... C> LibraryNode<detail::PopoverTrigger> PopoverTrigger(const PopoverPartProps& p, C&&... children);
```

Toggle trigger (`PopoverTrigger({...}, ...)`). Clones a single non-text element child (keeping its existing `data-slot`, or setting `data-slot="popover-trigger"` if absent) or wraps its children in `<button type="button" data-slot="popover-trigger">`. Sets `aria-haspopup="dialog"`, `aria-expanded="true"|"false"`, `aria-controls`, and `data-state="open"|"closed"`, toggling open state on unprevented click.

Example (`type_PopoverProps.inc`):

```cpp
#include "ui/components/popover.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex w-80 justify-center pt-2",
      Popover({.default_open = true},
          PopoverTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Dimensions")),
          PopoverContent({.classes = "w-72 flex flex-col gap-3"},
              PopoverHeader({},
                  PopoverTitle({}, "Dimensions"),
                  PopoverDescription({}, "Set the canvas size for this layer.")),
              div("grid grid-cols-2 gap-2 text-sm",
                  txt("text-muted-foreground", "Width"), txt("text-end font-medium", "960 px"),
                  txt("text-muted-foreground", "Height"), txt("text-end font-medium", "540 px")),
              div("flex justify-end",
                  PopoverClose({},
                      Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Done"))))));
}
```

Mounts an initially open `Popover` (`default_open = true`) with an outline `Button` inside `PopoverTrigger` and an anchored `PopoverContent` holding `PopoverHeader`, `PopoverTitle`, `PopoverDescription`, two layout rows, and a `PopoverClose` button.

```cpp
template<typename... C> LibraryNode<detail::PopoverAnchor> PopoverAnchor(const PopoverPartProps& p, C&&... children);
```

Custom positioning anchor (`PopoverAnchor({...}, ...)`). While mounted, a layout effect marks the popover as using a custom anchor so `PopoverContent` positions against this element instead of `PopoverTrigger` (reverting to the trigger when unmounted). Clones a single non-text element child or wraps children in `<div data-slot="popover-anchor">` with `classes`.

Example (`PopoverAnchor.inc`):

```cpp
#include "ui/components/popover.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("p-6",
      Popover({.default_open = true},
          PopoverAnchor({},
              div("flex w-80 items-center justify-between rounded-md border px-3 py-2 text-sm",
                  txt("", "Sync branch: main"),
                  PopoverTrigger({},
                      Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Change")))),
          PopoverContent({.classes = "w-80", .side = SideBottom, .align = overlay::AnchoredAlign::Start},
              PopoverHeader({},
                  PopoverTitle({}, "Target branch"),
                  PopoverDescription({}, "Aligned to the full status bar via PopoverAnchor.")))));
}
```

Wraps a status row in `PopoverAnchor` while keeping `PopoverTrigger` on the trailing `Change` button inside it, and aligns `PopoverContent` to `overlay::AnchoredAlign::Start` so the panel aligns with the full bar instead of the narrow button.

```cpp
template<typename... C> LibraryNode<detail::PopoverClose> PopoverClose(const PopoverPartProps& p, C&&... children);
```

Dismissal button (`PopoverClose({...}, ...)`). Clones a single non-text element child (preserving its `data-slot`, or adding `data-slot="popover-close"` if absent) or wraps children in `<button type="button" data-slot="popover-close">`, closing the enclosing `Popover` on unprevented click.

```cpp
template<typename... C> LibraryNode<detail::PopoverContent> PopoverContent(const PopoverContentProps& p, C&&... children);
```

Anchored dialog surface (`PopoverContent({...}, ...)`). Returns `nullptr` when unmounted; while open or animating out (`use_presence`), renders through `overlay::Portal`, `overlay::layer_scope`, and `overlay::AnchoredContent` into the top layer as `<div tabindex="-1" role="dialog" data-slot="popover-content" data-state="open"|"closed">`. `AnchoredContent` publishes `data-side`, `data-align`, and the `--ui-popover-*` geometry variables (`--ui-popover-content-transform-origin`, `--ui-popover-content-available-width`, `--ui-popover-content-available-height`, `--ui-popover-trigger-width`, `--ui-popover-trigger-height`).

```cpp
template<typename... C> Node* PopoverHeader(const PopoverPartProps& p, C&&... children);
```

Plain template builder (call directly as `PopoverHeader({...}, ...)`) emitting `<div data-slot="popover-header">` styled with `kPopoverHeader` (`flex flex-col gap-1 text-sm`). Use it at the top of `PopoverContent` to stack `PopoverTitle` and `PopoverDescription` with consistent vertical spacing; pass extra utility classes in `PopoverPartProps::classes` to merge after the defaults.

```cpp
template<typename... C> Node* PopoverTitle(const PopoverPartProps& p, C&&... children);
```

Plain template builder (call directly as `PopoverTitle({...}, ...)`) emitting `<div data-slot="popover-title">` styled with `kPopoverTitle` (`font-medium`). Place it as the first child of `PopoverHeader` for the concise heading line of the popover; pass extra utility classes in `PopoverPartProps::classes` when overriding typography or color.

```cpp
template<typename... C> Node* PopoverDescription(const PopoverPartProps& p, C&&... children);
```

Plain template builder (call directly as `PopoverDescription({...}, ...)`) emitting `<p data-slot="popover-description">` styled with `kPopoverDescription` (`text-muted-foreground`). Place it beneath `PopoverTitle` inside `PopoverHeader` for brief supporting copy explaining what the controls in `PopoverContent` adjust, passing any extra classes in `PopoverPartProps::classes`.

Example: `type_PopoverProps.inc`, above.
