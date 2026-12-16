Anchored floating dialog panel rendered in a top-layer portal (`ui/overlay.h`).

`Popover` coordinates open state (either internal via `default_open` or caller-owned via `open` and `on_open_change`), `PopoverTrigger` toggles it, `PopoverContent` anchors to the trigger (or to `PopoverAnchor` when mounted) with collision flipping and shifting, and `PopoverClose` dismisses it. `PopoverHeader`, `PopoverTitle`, and `PopoverDescription` provide consistent typography inside the panel.

Opening moves focus to the first tabbable descendant inside `PopoverContent` (or to the content container itself), Tab cycles inside (`loop = true`), and closing returns focus to `PopoverTrigger` unless dismissed by outside interaction (or an outside secondary press when `modal = true`). Escape or outside pointer/focus interaction closes the panel, while pressing `PopoverTrigger` toggles it. By default `modal` is `false`, so the underlying page stays interactive; setting `modal = true` marks the page inert and traps focus. `PopoverContent` uses `use_presence` so it remains mounted with `data-state="closed"` until its `animate-out` exit animation finishes.

Call every popover part directly without `component`: stateful parts (`Popover`, `PopoverTrigger`, `PopoverAnchor`, `PopoverClose`, and `PopoverContent`) mount themselves via `LibraryComponent`, and `PopoverHeader`, `PopoverTitle`, and `PopoverDescription` are plain template builders. The examples below also use `div`, `txt`, `Button`, `ButtonVariant`, `ButtonSize`, `SideBottom`, and `overlay::AnchoredAlign`.

## PopoverProps

Root configuration for `Popover`:

- `open`: `overlay::Controlled<bool>` (unset by default). When set, the parent owns the open state and clicks or dismissal call `on_open_change` without mutating internal state.
- `default_open`: initial open state when `open` is unset (`false` by default).
- `on_open_change`: `Fn<void(bool open)>` invoked whenever the open state changes or a controlled popover requests a different value.
- `modal`: when `false` (default), the rest of the page stays interactive and Tab loops only while focus is inside the panel; when `true`, elements below the portal layer become inert (ignoring pointer, focus, and wheel events) and focus is trapped inside `PopoverContent`.

## PopoverPartProps

Shared props for `PopoverTrigger`, `PopoverAnchor`, `PopoverClose`, `PopoverHeader`, `PopoverTitle`, and `PopoverDescription`:

- `classes`: utility classes merged after the default classes on `PopoverHeader`, `PopoverTitle`, and `PopoverDescription`, or applied to the fallback wrapper element (`<button type="button">` for `PopoverTrigger` and `PopoverClose`; `<div>` for `PopoverAnchor`) when the component receives text or multiple children. When `PopoverTrigger`, `PopoverAnchor`, or `PopoverClose` wraps a single non-text element child, that element is cloned directly without merging `classes`, and its existing `data-slot` (if any) is preserved.

## PopoverContentProps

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

## Popover

Context provider (`Popover({...}, ...)`) rendering no wrapper element of its own. Manages controllable open state, generates the shared `content_id` pairing `PopoverTrigger`'s `aria-controls` with `PopoverContent`'s `id`, and tracks whether a `PopoverAnchor` is currently mounted.

## PopoverTrigger

Toggle trigger (`PopoverTrigger({...}, ...)`). Clones a single non-text element child (keeping its existing `data-slot`, or setting `data-slot="popover-trigger"` if absent) or wraps its children in `<button type="button" data-slot="popover-trigger">`. Sets `aria-haspopup="dialog"`, `aria-expanded="true"|"false"`, `aria-controls`, and `data-state="open"|"closed"`, toggling open state on unprevented click.

## PopoverAnchor

Custom positioning anchor (`PopoverAnchor({...}, ...)`). While mounted, a layout effect marks the popover as using a custom anchor so `PopoverContent` positions against this element instead of `PopoverTrigger` (reverting to the trigger when unmounted). Clones a single non-text element child or wraps children in `<div data-slot="popover-anchor">` with `classes`.

## PopoverClose

Dismissal button (`PopoverClose({...}, ...)`). Clones a single non-text element child (preserving its `data-slot`, or adding `data-slot="popover-close"` if absent) or wraps children in `<button type="button" data-slot="popover-close">`, closing the enclosing `Popover` on unprevented click.

## PopoverContent

Anchored dialog surface (`PopoverContent({...}, ...)`). Returns `nullptr` when unmounted; while open or animating out (`use_presence`), renders through `overlay::Portal`, `overlay::layer_scope`, and `overlay::AnchoredContent` into the top layer as `<div tabindex="-1" role="dialog" data-slot="popover-content" data-state="open"|"closed">`. `AnchoredContent` publishes `data-side`, `data-align`, and the `--ui-popover-*` geometry variables (`--ui-popover-content-transform-origin`, `--ui-popover-content-available-width`, `--ui-popover-content-available-height`, `--ui-popover-trigger-width`, `--ui-popover-trigger-height`).

## PopoverHeader

Plain template builder (call directly as `PopoverHeader({...}, ...)`) emitting `<div data-slot="popover-header">` styled with `kPopoverHeader` (`flex flex-col gap-1 text-sm`). Use it at the top of `PopoverContent` to stack `PopoverTitle` and `PopoverDescription` with consistent vertical spacing; pass extra utility classes in `PopoverPartProps::classes` to merge after the defaults.

## PopoverTitle

Plain template builder (call directly as `PopoverTitle({...}, ...)`) emitting `<div data-slot="popover-title">` styled with `kPopoverTitle` (`font-medium`). Place it as the first child of `PopoverHeader` for the concise heading line of the popover; pass extra utility classes in `PopoverPartProps::classes` when overriding typography or color.

## PopoverDescription

Plain template builder (call directly as `PopoverDescription({...}, ...)`) emitting `<p data-slot="popover-description">` styled with `kPopoverDescription` (`text-muted-foreground`). Place it beneath `PopoverTitle` inside `PopoverHeader` for brief supporting copy explaining what the controls in `PopoverContent` adjust, passing any extra classes in `PopoverPartProps::classes`.

## type_PopoverProps.inc alt="An outline Dimensions trigger button centered above an open popover dialog showing a Dimensions title, description, Width and Height rows, and a small Done button" screen size=360x280

Mounts an initially open `Popover` (`default_open = true`) with an outline `Button` inside `PopoverTrigger` and an anchored `PopoverContent` holding `PopoverHeader`, `PopoverTitle`, `PopoverDescription`, two layout rows, and a `PopoverClose` button.

## PopoverAnchor.inc alt="A rounded status bar showing Sync branch: main with a Change button on the right, and an open Target branch popover anchored flush beneath the full status bar" screen size=380x230

Wraps a status row in `PopoverAnchor` while keeping `PopoverTrigger` on the trailing `Change` button inside it, and aligns `PopoverContent` to `overlay::AnchoredAlign::Start` so the panel aligns with the full bar instead of the narrow button.
