Overlay primitives: top-layer portals, dismissable layers, modal inertness, focus scopes, controllable state, anchored positioning with collision handling, and keyboard menu navigation.

`ui/overlay.h` provides the low-level building blocks shared by dialogs, sheets, drawers, popovers, tooltips, hover cards, menus, selects, comboboxes, and toasts. Every primitive runs on the UI thread, stores its per-instance records inside the calling component's hooks (`ui/tree.h`), and coordinates across the document through document-level event listeners (`ui/events.h`) and per-frame placement and focus updates run by `Runtime` (`ui/runtime.h`).

- **Top layer (`Portal`)**: renders children through `portal` into `Ui::overlay_root`, creating a dedicated stacking context per layer. Layers stack in open order within each tier (`tier = 0` for dialogs, popovers, menus, and tooltips; non-zero tiers above every tier-0 layer, such as toasts).
- **Dismissal and inertness (`use_dismissable_layer`, `layer_scope`, `use_dismissable_branch`, `Modal`)**: Escape dismisses only the topmost open layer; outside pointer presses and outside focus moves notify open layers in top-to-bottom order unless prevented or targeting a child layer or dismissable branch. Modal layers set `Document::modal` so everything below the topmost open modal layer becomes inert (no pointer hit testing, no focus, excluded from tab order, and wheel scrolling blocked).
- **Focus scopes (`use_focus_scope`, `tabbable_edges`)**: active scopes form a stack whose newest active scope handles initial auto-focus, `Tab` / `Shift+Tab` looping, edge trapping, outside-pointer focus retention, focus-guard tab ordering for portalled non-trapping content, and returning focus on close.
- **Anchored positioning (`AnchoredContent`, `AnchoredArrow`, `compute_placement`)**: places floating content relative to an anchor element or virtual rectangle, flipping and shifting against the viewport or a collision boundary, updating positions via paint-only `Element::offset` without relayout, and publishing only the CSS variables the content actually reads.
- **Controllable state (`Controlled`, `use_controllable_state`, `Controllable`, `ControllableSetter`)**: supports props that a parent may either control explicitly or leave unset so the component owns internal state.

Public signatures and examples share `u8`, `u32`, `u64`, `f32`, `usize`, `is_same` (`base/core.h`), `Str`, `String` (`base/str.h`), `Fn` (`base/fn.h`), `V2`, `Rect` (`base/math.h`), `Direction` (`text/direction.h`, re-exported in `ui/style.h`), `Side` (`SideTop`, `SideRight`, `SideBottom`, `SideLeft` in `ui/style.h`), `Document`, `Element`, `Tag`, `Event` (`ui/dom.h`), and `Node`, `Context`, `Ref`, `StateHandle`, `Site`, `LibraryComponent`, `LibraryNode` (`ui/tree.h`), including builder calls `component`, `div`, `el`, `txt`, `fragment`, `use_context`, and `use_ref`.

## kDirectionContext

Tree context (`iw::ui::kDirectionContext`, default `0`) sharing a subtree's writing direction across portals (provided by `DirectionProvider` in `ui/components/direction.h`). A value of `0` means no provider is active; non-zero values encode `1 + static_cast<u8>(Direction)`. `AnchoredContent` reads `kDirectionContext` when `AnchoredProps::dir` is empty so portalled content inherits its provider's direction even though its DOM parent is `Ui::overlay_root` rather than its trigger.

## direction_name

Converts a `Direction` value (`text/direction.h`, re-exported in `ui/style.h`) into its lowercase HTML `dir` attribute string (`iw::ui::direction_name`): `"rtl"` for `Direction::Rtl`, `"auto"` for `Direction::Auto`, and `"ltr"` for `Direction::Ltr` or any other enum value.

## kDirectionContext.inc

Reads `kDirectionContext` with `use_context(kDirectionContext)` inside a component and decodes any non-zero encoded byte back into a `Direction` passed to `direction_name`, returning an empty `Str` when no enclosing direction provider is active.

## data_state

Returns the standard `data-state` attribute value for boolean open state: `"open"` when `open` is `true`, and `"closed"` when `open` is `false`. Used by `Portal`, `Modal`, and overlay components so utility selectors like `data-[state=closed]:pointer-events-none` and exit animations match consistently.

## data_state.inc

Calls `data_state(true)` to return the literal `"open"` string, matching the `data-state` attribute written onto open portals, modal backdrops, and overlay content elements so utility selectors and presence animations can target open and closed states.

## Controlled

Value wrapper for a prop that a parent may either control explicitly (`set == true`) or leave unset (`set == false`, default) so the component manages internal state via `use_controllable_state`.

- **Members**: `value` (value-initialized by default) and `set` (`false` by default). Debug builds also record source location (`Site`) and borrow metadata internally for diagnostics; those fields do not participate in `operator==`.
- **Construction**: default construction leaves `set = false`. `Controlled(T v, Site at = Site())` sets `set = true`. When `T` is `Str`, additional constructors accept string literals (`consteval Controlled(const char (&lit)[N], Site at = Site())`) and lvalue `const String&` (borrowing `s.str()` until `own()` copies it); passing a temporary `String&&` or `const String&&` is rejected at compile time with an error at the caller's line.
- **Ownership (`own`)**: for `Controlled<Str>`, `own()` copies a set value into the active render region via `str(value)`. Props structs holding a `Controlled<Str>` define `void own()` calling `.own()` so `component` owns copied strings across renders; debug builds report missing `own` calls and report controlled value props given without a change handler on editable components.

## type_Controlled.inc

Shows `use_controllable_state` with both `Controlled<bool>` (defaulting to `false`) and `Controlled<Str>` (defaulting to `"general"`). For `Str`, the component owns an internal `String` copy so the default value and setter arguments may be transient.

## Controlled::operator==

Compares two `Controlled<T>` values: returns `true` when both are unset (`!set && !o.set`), or both are set and their `value` fields compare equal via value equality. Unset instances compare equal regardless of `value`, and debug metadata is ignored.

## Controlled_operator.inc

Invokes `self.operator==(o)` on two `const Controlled<bool>&` instances to determine whether both props are unset or both are explicitly set to the same boolean value, ignoring any debug metadata fields.

## ControllableSetter

Trivially copyable setter handle returned in `Controllable<T>::set` for updating a controllable value from event handlers and effects (safe to capture by value in callbacks).

- **Behavior**: when uncontrolled (`!prop.set`), writes the new value to internal component state immediately (before the next render) and invokes `on_change`; when controlled (`prop.set`), leaves internal state unchanged and requests the change through `on_change`.
- **No-op guards and safety**: does nothing if the owning component has already unmounted or if the requested value equals `current()`. Copies `on_change` onto the stack before invoking it so callbacks that synchronously unmount the component remain safe.

## type_ControllableSetter.inc

Calls `set_open(true)` on a `ControllableSetter<bool>` and `set_value("b")` on a `ControllableSetter<Str>`, demonstrating how component event handlers request state transitions uniformly regardless of whether the parent controls the prop or lets the component own it.

## ControllableSetter::current

Returns the live value of the controllable state: the parent's controlled `prop.value` when controlled, or the component's stored internal state when uncontrolled (reflecting updates made earlier in the same event before the next render). Returns a value-initialized `T{}` (empty `Str` for `ControllableSetter<Str>`) if the owning component has unmounted.

## ControllableSetter_current.inc

Calls `self.current()` on a `ControllableSetter<bool>` to read the live boolean value inside an event handler or effect, reflecting same-event uncontrolled updates rather than a potentially stale value captured at render time.

## ControllableSetter::operator()

Applies a new value `v` to the controllable state: returns immediately without invoking `on_change` if the owning component has unmounted or if `v` equals `current()`; otherwise updates internal state immediately when uncontrolled and invokes `on_change(v)` when non-null.

## ControllableSetter_operator.inc

Calls `self.operator()(v)` on a `ControllableSetter<bool>` to apply a new boolean value, updating internal state when the prop is uncontrolled and forwarding the requested change through `on_change` when non-null.

## Controllable

Return struct of `use_controllable_state`:

- `value`: the current `T` value for this render (`prop.value` when controlled, else internal state).
- `set`: a `ControllableSetter<T>` handle to read the latest value (`set.current()`) or request updates (`set(next)`).

## type_Controllable.inc

Reads `value.value` from a `const Controllable<bool>&` returned by `use_controllable_state` to inspect the active render-time boolean state for driving attributes like `data-state`, conditional portal mounting, or toggle button styling inside a component.

## use_controllable_state

Component hook combining an optional parent-controlled `Controlled<T>` prop with internal `use_state(default_value)` storage and an optional `on_change` callback (`nullptr` by default). Updates its internal slot with the latest `prop` and `on_change` on every render and returns `{current_value, setter}`.

## ControllableSetter-1

Explicit specialization `ControllableSetter<Str>` backed by an owned `StateHandle<String>` so callers can pass transient `Str` slices to `operator()(Str v)` safely.

- `current()` returns a `Str` view of the controlled value or internal `String`, valid until the next mutation or render (empty `Str` if unmounted).
- `operator()(Str v)` returns early if unmounted or `v == current()`. Otherwise copies `v` into the scratch arena before replacing the internal `String` in place (when uncontrolled) and passing the scratch copy to `on_change`, so `v` may safely alias the stored `String` and remains valid during `on_change` even if `on_change` synchronously rerenders or unmounts the component.

## use_controllable_state-1

`Str` overload of `use_controllable_state(Controlled<Str> prop, Str default_value, Fn<void(Str)> on_change = nullptr, Site site = Site())`. Stores internal uncontrolled state as an owned `String` initialized from `default_value` via `use_state_with`, and copies the returned `value` into the active render region via `str(...)` (valid until the component renders again). In debug builds, reports an error if `prop` still holds a borrowed caller `String` that was not copied by `Controlled<Str>::own()`.

## PortalProps

Configuration for `Portal`:

- `open`: boolean driving `data-state` on the layer element (`true` by default). While `false` (for example during an exit animation), the layer applies `pointer-events-none` so pointer input passes through to underlying content.
- `tier`: stacking tier (`0` by default). `0` applies `relative z-0` (dialogs, popovers, menus, tooltips); any non-zero value applies `relative z-10` so higher-tier layers (such as toasts) always paint above every tier-0 layer regardless of open order.
- `slot`: `data-slot` value on the layer element; empty defaults to `"portal"`.

## Portal

Inline template builder (creates no component instance) that renders `children...` through `portal` into `Ui::overlay_root` wrapped in a `<div data-overlay-layer="" data-slot="..." data-state="open"|"closed">` stacking context. Within each tier, layers paint in open order; because the layer element itself has zero flow height, children typically position themselves with `fixed` (such as `Modal` or `AnchoredContent`).

## type_PortalProps.inc alt="An underlying bordered card labeled Underlying page at top left with a floating Portalled top-layer card fixed at bottom right" screen size=360x160

Renders a normal bordered page card alongside `Portal(PortalProps{.open = true, .tier = 0, .slot = "banner-portal"}, ...)` containing a fixed floating card in the bottom-right corner of the viewport that paints above the underlying page in the top layer.

## LayerOptions

Dismissal and modality options passed to `use_dismissable_layer`:

- `open`: layer is active (dismissable, and modal if `modal` is `true`) only while `true` (`true` by default). Setting `open = false` during an exit animation unregisters the layer immediately so the underlying page becomes interactive right away.
- `modal`: when `true` (`false` by default), sets `Document::modal` to the layer boundary (`[data-overlay-layer]` ancestor if portalled, else the layer element itself), making everything below the topmost open modal layer inert. Toggling `modal` while `open` remains `true` updates the inert boundary on the next `overlays_frame` pass.
- `on_escape_key_down`: capture-phase `KeyDown` callback for `Key::Escape` delivered to the topmost open layer only. Call `e.prevent_default()` to keep the layer open (leaving the original key event unprevented); otherwise the original event is prevented and `on_dismiss` runs.
- `on_pointer_down_outside`: capture-phase `PointerDown` callback when a press lands outside the layer (`target == nullptr` when pressing inert or empty space), followed by `on_interact_outside`; calling `e.prevent_default()` in either suppresses dismissal. Layers below the topmost open modal layer receive no outside pointer notifications.
- `on_focus_outside`: capture-phase `FocusIn` callback when focus moves outside the layer (across all open layers, unless inside a dismissable branch), followed by `on_interact_outside`; calling `e.prevent_default()` in either suppresses dismissal.
- `on_interact_outside`: shared callback run after `on_pointer_down_outside` or `on_focus_outside` on the same per-layer `Event` copy if the document, target (when non-null), and open layer are still alive.
- `on_dismiss`: invoked at most once per user interaction (pointer press or key press) when an unprevented Escape, outside press, or outside focus dismisses the layer.

## type_LayerOptions.inc

Passes `el` and `LayerOptions` to `use_dismissable_layer(el, o)` inside a component to register a dismissable overlay layer on the document and obtain its `Layer*` handle for scoping nested child overlays with `layer_scope`.

## Layer

Opaque handle (`struct Layer;`) identifying a dismissable layer instance stored in the hooks of the component that called `use_dismissable_layer`. Pass the pointer returned by `use_dismissable_layer` to `layer_scope` so nested overlays opened from within the layer are treated as its children; never dereference or free it directly.

## type_Layer.inc alt="A rounded bordered popover card titled Parent dismissable layer with muted text explaining that nested overlays inside layer_scope count as inside this layer" width=360

Creates a dismissable layer with `use_dismissable_layer` attached to a panel ref and renders the card inside `layer_scope(layer, ...)` so any child popovers, menus, or dialogs opened from inside register as children of the parent layer.

## use_dismissable_layer

Component hook registering `el` as a dismissable layer in a layout effect while `o.open` is `true` and unregistering it when `o.open` becomes `false` or the component unmounts. Returns the component's `Layer*` handle (`nullptr` only if the internal ref slot is unavailable).

- **Stacking order**: inserts the layer immediately below any already-registered descendant layers (because child layout effects run before parent layout effects when mounted together), keeping bottom-to-top parent-before-child order.
- **Nested layer containment**: determines which layer an event target belongs to via the component tree (`context_at(target, kLayerContext)`, across portals) falling back to DOM containment, so clicks and focus moves inside a child `layer_scope` count as inside the parent even before the child registers or while the child animates out.

## layer_scope

Inline template helper wrapping `provide(kLayerContext, layer, children...)` so dismissable layers and focus scopes mounted inside `children...` know `layer` is their parent. Events targeting inside a child layer do not trigger outside dismissal or trapped focus pull-back on ancestor layers.

## use_dismissable_branch

Component hook registering `el` in a layout effect (and removing it on unmount) as a dismissable branch. Pointer presses and focus moves inside `el`'s subtree are treated as inside every open dismissable layer and excluded from trapping focus scope refocus, so interacting with a toast viewport does not dismiss an open popover, menu, or dialog.

## use_dismissable_branch.inc

Calls `use_dismissable_branch(el)` inside a floating container component such as a toast viewport so clicking or moving focus into `el`'s subtree does not dismiss open dialogs, popovers, or menus on the same document.

## FocusScopeOptions

Options passed to `use_focus_scope`:

- `active`: manages focus while `true` (`true` by default). Activating records the current `doc->focus` (if outside `container`) as the fallback return target and queues initial auto-focus; deactivating removes the scope, cancels its pending focus moves, runs `on_unmount_auto_focus`, and queues focus return unless prevented.
- `trapped`: while `true` (`false` by default) and this scope is the newest active scope on the stack, prevents default on capture-phase `PointerDown` outside the scope (and outside child layers and dismissable branches) to keep focus inside, queues refocus (to the last focused element inside the container if still contained and focusable, else the first tabbable descendant, else `container`) if `FocusIn` escapes outside, and stops `Tab` / `Shift+Tab` at the scope's edges unless `loop` is also `true`.
- `loop`: when `true` (`false` by default), `Tab` past the last tabbable inside `container` wraps to the first tabbable and `Shift+Tab` before the first wraps to the last (staying put if no descendant is tabbable).
- `initial_focus`: preferred element focused on activation if non-null and focusable. When unset or unfocusable, focuses the first tabbable descendant whose tag is not `Tag::A`, falling back to `container` itself (give `container` `->tab_index(-1)` so it can receive focus). Skipped if focus is already inside `container` or a child layer.
- `return_focus`: explicit target to restore focus to on deactivation (overrides the element that had focus on activation). Return only fires if focus is currently null or still inside `container` (or a child layer); if the user already moved focus elsewhere, it stays there.
- `anchor`: focus-guard trigger element used only when `!loop && !trapped` (non-trapping portalled content). `Tab` from `anchor` moves into the scope's first tabbable (or focusable `container`), `Shift+Tab` from the scope's start returns to `anchor`, and `Tab` past the scope's end moves to the next non-inert tabbable after `anchor` in tree order (skipping `container`'s subtree; positive `tab_index` values are not ordered first by this guard walk).
- `on_mount_auto_focus`: runs in `overlays_frame` before initial focus moves (`EventType::Focus`, `target = container`); call `e.prevent_default()` to leave focus where it is.
- `on_unmount_auto_focus`: runs synchronously during deactivation (`EventType::Focus`, `target = container` or `nullptr` if already destroyed); call `e.prevent_default()` to suppress queued focus return. Set state or prevent default here rather than moving focus directly during unmount.

## use_focus_scope

Component hook managing keyboard focus within `container` while `o.active` is `true`, activating and deactivating in a layout effect keyed on `o.active`. Active scopes form a LIFO stack where only the newest active scope handles `Tab` interception, pointer focus retention, and trapped pull-back; deactivating restores control to the previous active scope. Actual focus moves (initial auto-focus, focus return, and trapped refocus) execute in `overlays_frame` after layout effects finish.

## type_FocusScopeOptions.inc

Calls `use_focus_scope(container, o)` inside an overlay component to register the container's focus scope, activating initial auto-focus, keyboard tab looping or edge trapping, outside-pointer focus retention, and focus restoration when the overlay closes.

## tabbable_edges

Walks `root`'s subtree in tree order (`root` itself excluded) and writes the first and last tabbable descendants into `*first` and `*last` (`first` and `last` must be non-null; both are set to `nullptr` if `root` is `nullptr` or contains no tabbable descendants). Skips unstyled and `Display::None` subtrees, elements with `Visibility != Visibility::Visible` or `StateDisabled`, elements with `tab_index < -1`, and elements with `tab_index == -1` unless natively focusable (`Tag::Button`, `Tag::Input`, `Tag::TextArea`, or `Tag::A` with an `"href"` attribute). Note `tabbable_edges` does not filter `StateInert`; `use_focus_scope`'s internal `Tab` edge walk skips `StateInert` subtrees separately.

## tabbable_edges.inc

Calls `tabbable_edges(root, first, last)` on an overlay container to locate its first and last tabbable descendant elements in tree order for custom keyboard focus wrapping, edge detection, or automated focus tests.

## ModalProps

Configuration for `Modal`:

- `open`: open state (`true` by default); propagates to `portal.open`, `layer.open`, `focus.active`, and `data-state` on both backdrop and content.
- `backdrop`: utility classes for the optional backdrop `<div>` painted beneath the content (empty by default, rendering no backdrop).
- `backdrop_slot`: `data-slot` value on the backdrop element (`"overlay"` by default).
- `backdrop_ref`: optional `Ref<Element*>` attached to the backdrop element when it animates out with its own `use_presence` hook.
- `portal`: `PortalProps` forwarded to `Portal` (its `open` field is overridden by `ModalProps::open`).
- `layer`: `LayerOptions` forwarded to `use_dismissable_layer` (`open` is overridden by `ModalProps::open` and `modal` is forced to `true`).
- `focus`: `FocusScopeOptions` forwarded to `use_focus_scope` (`active` is overridden by `ModalProps::open`, and `trapped` and `loop` are forced to `true`).

## Modal

Direct-call `LibraryComponent` (`Modal(p, content)`) combining `Portal`, an optional backdrop `<div>`, a modal `use_dismissable_layer`, a trapped looping `use_focus_scope`, and `layer_scope`. Takes the first non-null child: clones an element node (or wraps any non-element child in an unstyled `div`), sets `data-state`, reuses the child's existing `Ref<Element*>` if present or attaches an internal ref, and sets `tab_index(-1)` if the child has no explicit `tab_index` so the focus scope can focus the box itself when no descendant is tabbable.

## type_ModalProps.inc alt="A darkened backdrop covering muted background text with a centered rounded Confirm archive modal dialog card above it" screen size=360x200

Renders a background page card underneath an open `Modal` with a semi-transparent `bg-black/50` backdrop and a centered dialog card. While open, the background card is inert and focus is trapped inside the modal card.

## AnchoredAlign

Alignment of floating content along the anchor edge perpendicular to `Side`:

- `AnchoredAlign::Start`: aligns the floating content's start edge with the anchor's start edge (left on `SideTop` / `SideBottom` in LTR, right in RTL; top on `SideLeft` / `SideRight`).
- `AnchoredAlign::Center`: centers the floating content along the anchor edge.
- `AnchoredAlign::End`: aligns the floating content's end edge with the anchor's end edge (right on `SideTop` / `SideBottom` in LTR, left in RTL; bottom on `SideLeft` / `SideRight`).

## type_AnchoredAlign.inc

Calls `align_name(AnchoredAlign::Start)` to obtain the lowercase `"start"` string, matching the `data-align` attribute written onto anchored floating content after `compute_placement` resolves logical alignment along the chosen side of the anchor element.

## side_name

Converts a `Side` value (`ui/style.h`) into its lowercase `data-side` attribute string: `"top"` (`SideTop`), `"right"` (`SideRight`), `"bottom"` (`SideBottom`), or `"left"` (`SideLeft`), falling back to `"bottom"` for any out-of-range enum value.

## side_name.inc

Calls `side_name(Side::SideTop)` to obtain the lowercase `"top"` string, matching the `data-side` attribute published by `AnchoredContent` and `AnchoredArrow` so CSS utility selectors can drive side-specific slide animations and arrow rotation.

## align_name

Converts an `AnchoredAlign` value into its lowercase `data-align` attribute string: `"start"` for `AnchoredAlign::Start`, `"center"` for `AnchoredAlign::Center`, and `"end"` for `AnchoredAlign::End` (falling back to `"center"` for out-of-range values).

## Insets

Four-sided inset padding in logical pixels (`top`, `right`, `bottom`, `left`, all `0` by default), used for collision padding in `PlacementInput::padding` and `AnchoredProps::collision_padding`. Provides default construction, uniform `Insets(f32 all)`, and explicit `Insets(f32 t, f32 r, f32 b, f32 l)`.

## Insets::operator==

Defaulted memberwise floating-point equality comparing `top`, `right`, `bottom`, and `left` in order, returning `true` only when all four inset edges compare equal so `AnchoredContent` can detect collision-padding changes between frames.

## type_Insets.inc

Constructs a uniform `Insets(8)` and an explicit four-sided `Insets(8, 8, 8, 8)` padding value and compares them with `operator==`, confirming all four edges match identically and returning `true`.

## PlacementInput

Pure geometric input to `compute_placement`, with all coordinates and sizes in window logical pixels:

- `anchor`: anchor element's border box.
- `anchor_clip`: clipping rectangle of the anchor's scroll ancestors (`{-1e7f, -1e7f, 1e7f, 1e7f}` by default), intersected with `boundary` when checking `hide_when_detached`.
- `floating`: size of the floating content box.
- `boundary`: collision boundary rectangle (typically the viewport or its intersection with a boundary element).
- `side`: preferred side (`SideBottom` by default); `align`: preferred alignment (`AnchoredAlign::Center` by default).
- `side_offset` (`0`): gap along the main axis away from the anchor; `align_offset` (`0`): shift along the cross axis away from the aligned edge (applied for `Start` and `End` only).
- `avoid_collisions` (`true`): enables shifting along the side and flipping across fallback placements.
- `padding`: `Insets` collision margin inside `boundary` (`0` on all sides by default).
- `sticky_always` (`false`): when `false`, shifting stops before sliding past the anchor's bounds; when `true`, content may shift further to remain inside `boundary`.
- `hide_when_detached` (`false`): computes `Placement::anchor_hidden` when `anchor` is completely clipped outside `intersect(anchor_clip, boundary)` inset by `padding`.
- `arrow` (`false`), `arrow_size`, `arrow_client` (`<= 0` falls back to `floating`), and `arrow_padding` (`0`): arrow geometry and edge margin for centering an arrow on the anchor.
- `dpr` (`1`): device pixel ratio used to round `Placement::pos` to whole device pixels.
- `rtl` (`false`): mirrors `Start` and `End` physically on `SideTop` and `SideBottom` while reporting logical alignment in `Placement::align`.

## type_PlacementInput.inc

Builds a `PlacementInput` for a 100 x 32 px anchor near the bottom of a 360 x 200 px boundary (`{130, 150, 230, 182}`) with a 180 x 96 px floating panel, `SideBottom`, `side_offset = 6`, and `Insets(8)` collision padding, then calls `compute_placement(in)` (which flips to `SideTop` where the panel fits).

## Placement

Geometric result returned by `compute_placement`:

- `pos`: top-left position of the floating content in window logical pixels, rounded to device pixels (`floorf(v * dpr + 0.5f) / dpr`).
- `side` (`SideBottom` default) and `align` (`AnchoredAlign::Center` default): resolved side after flipping and logical alignment (restored from RTL mirroring).
- `arrow_offset` (`0`): arrow start coordinate along the content edge in its containing block's padding box; `arrow_hidden` (`true` by default): `true` when `in.arrow` is `false` or the clamped arrow cannot point at the anchor's center.
- `available_width`, `available_height` (`0`): remaining room inside `boundary` inset by `padding` at the chosen placement.
- `origin_x`, `origin_y`, `origin_x_pct`, `origin_y_pct`: CSS transform origin. When `arrow_hidden` is `false`, sits at the arrow tip (`arrow_offset + arrow_len / 2` in px along the cross axis with `origin_*_pct == false`, and `-arrow_h` for `SideBottom`/`SideRight` or `floating + arrow_h` for `SideTop`/`SideLeft` along the main axis). When `arrow_hidden` is `true`, sits on the anchor-facing edge of the floating box (`0%`, `50%`, or `100%` along the cross axis with `origin_*_pct == true`, and `0` for `SideBottom`/`SideRight` or `floating` for `SideTop`/`SideLeft` along the main axis).
- `anchor_hidden` (`false`): `true` when `hide_when_detached` is enabled and `anchor` has no overlap with `intersect(anchor_clip, boundary)` inset by `padding`.

## type_Placement.inc

Reads `value.pos` from a `const Placement&` result returned by `compute_placement` to obtain the device-pixel-rounded top-left logical coordinates where floating content should be placed relative to the window viewport.

## compute_placement

Pure deterministic layout math implementing the five-step floating placement pipeline (with up to 50 reset retries when flipping or adjusting for small-anchor arrows):

1. **Offset**: shifts away from `anchor` by `side_offset + (arrow ? arrow_size.y : 0)` on the main axis and by `align_offset` away from the aligned edge on the cross axis (`Start`/`End` only).
2. **Shift** (when `avoid_collisions`): clamps along the side inside `boundary` inset by `padding`, and unless `sticky_always` is `true`, clamps against the anchor's bounds so content stays attached to its anchor.
3. **Flip** (when `avoid_collisions`): tests candidate placements (`2` candidates for `Center`, `4` for `Start`/`End` varying side and alignment). Accepts the first zero-overflow candidate; if all overflow, chooses the first candidate fitting on its main side with least primary alignment overflow, or else the candidate with the smallest sum of positive overflows.
4. **Available size**: calculates `available_width` and `available_height` inside `boundary` inset by `padding`.
5. **Arrow** (when `arrow`): centers the arrow on the anchor clamped within `[pad, client - arrow_len - pad]` (`pad = min(arrow_padding, client / 2 - arrow_len / 2 - 1)`). If a non-center alignment against a narrow anchor clamps the arrow, shifts the floating box once and restarts the pipeline.

Finally rounds `pos` to `dpr`, computes the transform origin, and evaluates `anchor_hidden` when `hide_when_detached` is `true`.

## AnchoredVar

Unscoped `u8` enum indexing the five CSS custom properties `AnchoredContent` can publish on its wrapper (with sentinel `AnchoredVarCount = 5`):

- `AnchoredVarOrigin` (`0`): `--ui-anchored-transform-origin` and `--ui-<name>-content-transform-origin`.
- `AnchoredVarAvailableWidth` (`1`): `--ui-anchored-available-width` and `--ui-<name>-content-available-width`.
- `AnchoredVarAvailableHeight` (`2`): `--ui-anchored-available-height` and `--ui-<name>-content-available-height`.
- `AnchoredVarAnchorWidth` (`3`): `--ui-anchored-anchor-width` and `--ui-<name>-trigger-width`.
- `AnchoredVarAnchorHeight` (`4`): `--ui-anchored-anchor-height` and `--ui-<name>-trigger-height`.

The named `--ui-<name>-*` aliases are published only when `AnchoredProps::name` is non-empty (truncated to 47 bytes if longer). Only variables actually read by the wrapper or its descendants (detected via style variable-read bloom filters) are published, preventing unnecessary rerenders when scrolling unused variables.

## type_AnchoredVar.inc

References `AnchoredVar::AnchoredVarOrigin` as a `constexpr` enum value identifying the transform-origin variable slot published on the wrapper as `--ui-anchored-transform-origin` and any named `--ui-<name>-content-transform-origin` alias whenever descendant styles read that custom property.

## AnchoredProps

Configuration for `AnchoredContent`:

- `anchor`: `Ref<Element*>` to the trigger element (ignored when `virtual_anchor` is `true`).
- `virtual_anchor` (`false`) and `anchor_rect`: when `true`, positions against `anchor_rect` in window logical pixels (such as a context menu's pointer coordinates) clipped against the viewport instead of an element.
- `side` (`SideBottom`), `align` (`AnchoredAlign::Center`), `side_offset` (`0`), `align_offset` (`0`), `avoid_collisions` (`true`), `collision_padding` (`Insets{}`), `sticky_always` (`false`), `hide_when_detached` (`false`), `arrow_padding` (`0`): forwarded to `PlacementInput`.
- `collision_boundary`: optional `Ref<Element*>` whose border box is intersected with the viewport to form the collision boundary.
- `name`: component name (`"popover"`, `"tooltip"`, `"select"`, `"dropdown-menu"`, etc.) for publishing `--ui-<name>-*` CSS variables alongside the generic `--ui-anchored-*` variables.
- `dir`: explicit `"rtl"`, `"ltr"`, or `"auto"` written as the wrapper's `dir` attribute; when empty, falls back to `kDirectionContext`, otherwise inherits from the document.

## AnchoredContent

Direct-call `LibraryComponent` (`AnchoredContent(p, content)`) that positions floating content against an anchor inside a fixed wrapper (`<div data-ui-anchored-content-wrapper>`).

- **DOM output**: clones the first non-null child element node (or wraps any non-element child in an unstyled `div`) with `data-side` and `data-align`, sets `data-detached` (applying `invisible pointer-events-none`) when `hide_when_detached` clips the anchor away, publishes only read CSS variables, and provides arrow context to descendant `AnchoredArrow` components.
- **Frame updates**: `overlays_frame` updates mounted anchored wrappers in newest-first order (plus follow-up rounds when an anchor resides inside another anchored wrapper). It skips measurement whenever viewport, scale, options, variable reads, and ancestor `DirtyPaint` flags are unchanged; when only position changes, it updates `Element::offset` directly (paint-only, no rerender or relayout) and rerenders only when `data-side`, `data-align`, arrow visibility, detached state, or published variable values change.

## type_AnchoredProps.inc alt="A bordered Display options button near the top left with a floating Anchored panel popover positioned 6 px directly below it" screen size=360x160

Renders a `Display options` trigger button holding a `Ref<Element*>` and a portalled `AnchoredContent` popover positioned 6 px below it (`side = SideBottom`, `align = AnchoredAlign::Center`, `side_offset = 6`, `name = "popover"`), shifting to remain inside the viewport boundary.

## AnchoredArrowProps

Configuration for `AnchoredArrow`:

- `classes`: utility classes for the inner arrow `<div>` (for example a rotated square matching a tooltip's background). When empty (default), `AnchoredArrow` renders a built-in `10 x 5` px triangle filled with `currentColor` (`bg-current`).

## AnchoredArrow

Direct-call `LibraryComponent` (`AnchoredArrow(p)`) rendered inside `AnchoredContent`'s content subtree. Registers its `<span data-side="...">` wrapper with the enclosing `AnchoredContent` in a layout effect so `compute_placement` accounts for the arrow's size, centers it on the anchor along the facing content edge, rotates it to match `data-side` (`180` deg on `bottom`, `90` deg on `right`, `-90` deg on `left`), and adds `data-hidden` (`invisible`) whenever the arrow cannot point at the anchor.

## type_AnchoredArrowProps.inc alt="A bordered Export button near the top left with a high-contrast Export document (Ctrl+E) tooltip bubble and a matching upward arrow pointing at the button directly below it" screen size=360x140

Renders an `Export` trigger button with a portalled `AnchoredContent` bubble labeled `Export document (Ctrl+E)` and an `AnchoredArrow` styled with a rotated `bg-foreground` square pointing directly up at the center of the trigger button.

## MenuNavOptions

Options for `menu_key`:

- `role`: required `"role"` attribute value on navigable items (`"menuitem"` by default); when empty, matches any focusable non-disabled descendant.
- `loop`: wraps from last item to first and first to last on arrow navigation (`true` by default).
- `horizontal`: uses `ArrowRight` / `ArrowLeft` instead of `ArrowDown` / `ArrowUp` (`false` by default).
- `typeahead`: enables prefix search on `EventType::Text` events (`true` by default).
- `rtl`: when `true` and `horizontal` is `true`, reverses forward and backward arrow keys so `ArrowLeft` moves forward (`false` by default).

## type_MenuNavOptions.inc

Reads `value.role` from a `const MenuNavOptions&` (defaulting to `"menuitem"`) to inspect which ARIA item role attribute `menu_key` filters on when discovering navigable focusable descendants inside a menu container.

## menu_key

Keyboard roving-focus and typeahead handler for menus and lists (`doc` must be non-null; returns `false` immediately if `root` is `nullptr` or `e.prevented`). Call from the menu container's `KeyDown` and `Text` handlers, passing `Ui::now()` as `now`.

- **Navigable items**: walks rendered (`style != nullptr` and `Display != Display::None`) descendants of `root` matching `o.role` (if non-empty) that satisfy `is_focusable` and are not disabled (`StateDisabled`, `"data-disabled"`, or `aria-disabled="true"`).
- **KeyDown handling**: ignores events with Ctrl, Alt, or Super modifiers. Handles arrow keys (`Down`/`Up`, or `Right`/`Left` when `horizontal`, flipped by `rtl`), `Home`/`PageUp` (first item), and `End`/`PageDown` (last item): calls `e.prevent_default()`, clears the typeahead buffer, and moves focus via `focus_into_view(doc, item, root)`. On `Enter`, `KpEnter`, or `Space` (when not mid-typeahead), dispatches a synthetic left `EventType::Click` to non-native items; `Tag::Button` and `Tag::A` with `"href"` return `false` so `ui/events.h` handles native activation.
- **Typeahead (`Text` events)**: when `o.typeahead` is `true` and `e.text` is non-empty, appends up to `32` bytes into the per-document buffer (resetting after `1,000,000,000` ns = 1 second or when `root` changes), calls `e.prevent_default()`, and focuses the next item whose subtree text (ignoring leading spaces, tabs, and newlines) matches ASCII case-insensitively. Repeating a single Unicode scalar cycles through matching items starting with that character, skipping the currently focused item.
- **Re-entrancy**: does not read `o` after moving focus, so focus handlers that unmount the menu or destroy `o`'s owner are safe.

## menu_key.inc

Forwards a keyboard or text `Event& e` to `menu_key(doc, root, e, 1)` with default `MenuNavOptions` (`role = "menuitem"`, `loop = true`, vertical arrow navigation, and typeahead enabled) and returns whether the event was handled.

## OverlayStats

Diagnostic snapshot returned by `overlay_stats(doc)`:

- `layers`: count of currently open dismissable layers.
- `scopes`: count of currently active focus scopes.
- `anchored_overlays`: count of currently mounted `AnchoredContent` instances.
- `placements`: cumulative number of `compute_placement` runs executed on `doc` since overlay state was initialized.

## type_OverlayStats.inc

Reads `value.layers` from a `const OverlayStats&` snapshot returned by `overlay_stats` to inspect how many dismissable overlay layers are currently open on the document for diagnostics or automated tests.

## overlay_stats

Returns an `OverlayStats` snapshot for `doc` (`doc` must be non-null) in O(1) time. Returns a zero-initialized `OverlayStats` without allocating if no overlay primitive has initialized state on `doc` yet.

## overlay_stats.inc

Calls `overlay_stats(doc)` on a `const Document*` to snapshot the document's active dismissable layer count, active focus scope count, mounted anchored overlay count, and cumulative placement computation counter without allocating.

## kLayerContext

Tree context (`iw::ui::overlay::kLayerContext`, default `nullptr`) holding the `Layer*` of the nearest enclosing `layer_scope` in the component tree (propagated across portals). Read by `use_dismissable_layer` to establish parent-child layer relationships and by `context_at` during outside-dismissal and trapped-focus containment checks.

## kLayerContext.inc

Calls `use_context(kLayerContext)` inside a component to obtain the `Layer*` handle of the nearest enclosing `layer_scope`, returning `nullptr` when the component is not rendered inside a dismissable layer scope.
