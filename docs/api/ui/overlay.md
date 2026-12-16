# `ui/overlay.h`

Overlay primitives: top-layer portals, dismissable layers, modal inertness, focus scopes, controllable state, anchored positioning with collision handling, and keyboard menu navigation.

`ui/overlay.h` provides the low-level building blocks shared by dialogs, sheets, drawers, popovers, tooltips, hover cards, menus, selects, comboboxes, and toasts. Every primitive runs on the UI thread, stores its per-instance records inside the calling component's hooks (`ui/tree.h`), and coordinates across the document through document-level event listeners (`ui/events.h`) and per-frame placement and focus updates run by `Runtime` (`ui/runtime.h`).

- **Top layer (`Portal`)**: renders children through `portal` into `Ui::overlay_root`, creating a dedicated stacking context per layer. Layers stack in open order within each tier (`tier = 0` for dialogs, popovers, menus, and tooltips; non-zero tiers above every tier-0 layer, such as toasts).
- **Dismissal and inertness (`use_dismissable_layer`, `layer_scope`, `use_dismissable_branch`, `Modal`)**: Escape dismisses only the topmost open layer; outside pointer presses and outside focus moves notify open layers in top-to-bottom order unless prevented or targeting a child layer or dismissable branch. Modal layers set `Document::modal` so everything below the topmost open modal layer becomes inert (no pointer hit testing, no focus, excluded from tab order, and wheel scrolling blocked).
- **Focus scopes (`use_focus_scope`, `tabbable_edges`)**: active scopes form a stack whose newest active scope handles initial auto-focus, `Tab` / `Shift+Tab` looping, edge trapping, outside-pointer focus retention, focus-guard tab ordering for portalled non-trapping content, and returning focus on close.
- **Anchored positioning (`AnchoredContent`, `AnchoredArrow`, `compute_placement`)**: places floating content relative to an anchor element or virtual rectangle, flipping and shifting against the viewport or a collision boundary, updating positions via paint-only `Element::offset` without relayout, and publishing only the CSS variables the content actually reads.
- **Controllable state (`Controlled`, `use_controllable_state`, `Controllable`, `ControllableSetter`)**: supports props that a parent may either control explicitly or leave unset so the component owns internal state.

Public signatures and examples share `u8`, `u32`, `u64`, `f32`, `usize`, `is_same` (`base/core.h`), `Str`, `String` (`base/str.h`), `Fn` (`base/fn.h`), `V2`, `Rect` (`base/math.h`), `Direction` (`text/direction.h`, re-exported in `ui/style.h`), `Side` (`SideTop`, `SideRight`, `SideBottom`, `SideLeft` in `ui/style.h`), `Document`, `Element`, `Tag`, `Event` (`ui/dom.h`), and `Node`, `Context`, `Ref`, `StateHandle`, `Site`, `LibraryComponent`, `LibraryNode` (`ui/tree.h`), including builder calls `component`, `div`, `el`, `txt`, `fragment`, `use_context`, and `use_ref`.

```cpp
inline const Context<u8> kDirectionContext;
```

Tree context (`iw::ui::kDirectionContext`, default `0`) sharing a subtree's writing direction across portals (provided by `DirectionProvider` in `ui/components/direction.h`). A value of `0` means no provider is active; non-zero values encode `1 + static_cast<u8>(Direction)`. `AnchoredContent` reads `kDirectionContext` when `AnchoredProps::dir` is empty so portalled content inherits its provider's direction even though its DOM parent is `Ui::overlay_root` rather than its trigger.

```cpp
inline Str direction_name(Direction d);
```

Converts a `Direction` value (`text/direction.h`, re-exported in `ui/style.h`) into its lowercase HTML `dir` attribute string (`iw::ui::direction_name`): `"rtl"` for `Direction::Rtl`, `"auto"` for `Direction::Auto`, and `"ltr"` for `Direction::Ltr` or any other enum value.

Example (`kDirectionContext.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

Str example() {
  u8 v = use_context(kDirectionContext);
  return v ? direction_name((Direction)(v - 1)) : Str();
}
```

Reads `kDirectionContext` with `use_context(kDirectionContext)` inside a component and decodes any non-zero encoded byte back into a `Direction` passed to `direction_name`, returning an empty `Str` when no enclosing direction provider is active.

```cpp
inline Str data_state(bool open);
```

Returns the standard `data-state` attribute value for boolean open state: `"open"` when `open` is `true`, and `"closed"` when `open` is `false`. Used by `Portal`, `Modal`, and overlay components so utility selectors like `data-[state=closed]:pointer-events-none` and exit animations match consistently.

Example (`data_state.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

auto example() {
  return data_state(true);
}
```

Calls `data_state(true)` to return the literal `"open"` string, matching the `data-state` attribute written onto open portals, modal backdrops, and overlay content elements so utility selectors and presence animations can target open and closed states.

```cpp
template<typename T> struct Controlled {
  T value{};
  bool set = false;
  constexpr Controlled() = default;
  // at: where the value is given (the caller's line). In debug, a value component given a set value
  // that no change reaches (no change callback, neither read only nor disabled) reports it once per
  // site, e.g. Input: .value with no on_input drops every edit; use .default_value for a starting value
  constexpr Controlled(T v, Site at = Site());
  // Controlled<Str> also takes a literal or a String. The component copies a String when it is
  // called, so a local String is fine; a temporary String is refused.
  template<usize N> consteval Controlled(const char (&lit)[N], Site at = Site()) requires is_same<T, Str>;
  Controlled(const String& s, Site at = Site()) requires is_same<T, Str>;
  // A temporary String (String&& or const String&&) is a compile error at the caller's line.
  template<typename S> Controlled(S&&) requires is_same<T, Str> && (is_same<S, String> || is_same<S, const String>);
  // Props holding one define void own() { value.own(); }: component() calls it on its copy. In
  // debug, component() reports a props type whose copy still views a caller's String (once per type).
  void own() requires is_same<T, Str>;  // copies a set value into the render region
  bool operator==(const Controlled& o) const;
};
```

Value wrapper for a prop that a parent may either control explicitly (`set == true`) or leave unset (`set == false`, default) so the component manages internal state via `use_controllable_state`.

- **Members**: `value` (value-initialized by default) and `set` (`false` by default). Debug builds also record source location (`Site`) and borrow metadata internally for diagnostics; those fields do not participate in `operator==`.
- **Construction**: default construction leaves `set = false`. `Controlled(T v, Site at = Site())` sets `set = true`. When `T` is `Str`, additional constructors accept string literals (`consteval Controlled(const char (&lit)[N], Site at = Site())`) and lvalue `const String&` (borrowing `s.str()` until `own()` copies it); passing a temporary `String&&` or `const String&&` is rejected at compile time with an error at the caller's line.
- **Ownership (`own`)**: for `Controlled<Str>`, `own()` copies a set value into the active render region via `str(value)`. Props structs holding a `Controlled<Str>` define `void own()` calling `.own()` so `component` owns copied strings across renders; debug builds report missing `own` calls and report controlled value props given without a change handler on editable components.

Example (`type_Controlled.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

auto example(Controlled<bool> value) { return use_controllable_state(value, false); }

// Str: the component keeps its own copy, so the default may be a transient string.
auto example_str(Controlled<Str> value) { return use_controllable_state(value, Str("general")); }
```

Shows `use_controllable_state` with both `Controlled<bool>` (defaulting to `false`) and `Controlled<Str>` (defaulting to `"general"`). For `Str`, the component owns an internal `String` copy so the default value and setter arguments may be transient.

```cpp
// Controlled member
bool operator==(const Controlled& o) const;
```

Compares two `Controlled<T>` values: returns `true` when both are unset (`!set && !o.set`), or both are set and their `value` fields compare equal via value equality. Unset instances compare equal regardless of `value`, and debug metadata is ignored.

Example (`Controlled_operator.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

decltype(auto) example(const Controlled<bool>& self, const Controlled<bool>& o) {
  return self.operator==(o);
}
```

Invokes `self.operator==(o)` on two `const Controlled<bool>&` instances to determine whether both props are unset or both are explicitly set to the same boolean value, ignoring any debug metadata fields.

```cpp
template<typename T> struct ControllableSetter {
  T current() const;
  void operator()(T v) const;
};
```

Trivially copyable setter handle returned in `Controllable<T>::set` for updating a controllable value from event handlers and effects (safe to capture by value in callbacks).

- **Behavior**: when uncontrolled (`!prop.set`), writes the new value to internal component state immediately (before the next render) and invokes `on_change`; when controlled (`prop.set`), leaves internal state unchanged and requests the change through `on_change`.
- **No-op guards and safety**: does nothing if the owning component has already unmounted or if the requested value equals `current()`. Copies `on_change` onto the stack before invoking it so callbacks that synchronously unmount the component remain safe.

Example (`type_ControllableSetter.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

void example(ControllableSetter<bool> set_open, ControllableSetter<Str> set_value) {
  set_open(true);
  set_value("b");
}
```

Calls `set_open(true)` on a `ControllableSetter<bool>` and `set_value("b")` on a `ControllableSetter<Str>`, demonstrating how component event handlers request state transitions uniformly regardless of whether the parent controls the prop or lets the component own it.

```cpp
// ControllableSetter member
T current() const;
```

Returns the live value of the controllable state: the parent's controlled `prop.value` when controlled, or the component's stored internal state when uncontrolled (reflecting updates made earlier in the same event before the next render). Returns a value-initialized `T{}` (empty `Str` for `ControllableSetter<Str>`) if the owning component has unmounted.

Example (`ControllableSetter_current.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

decltype(auto) example(const ControllableSetter<bool>& self) {
  return self.current();
}
```

Calls `self.current()` on a `ControllableSetter<bool>` to read the live boolean value inside an event handler or effect, reflecting same-event uncontrolled updates rather than a potentially stale value captured at render time.

```cpp
// ControllableSetter member
void operator()(T v) const;
```

Applies a new value `v` to the controllable state: returns immediately without invoking `on_change` if the owning component has unmounted or if `v` equals `current()`; otherwise updates internal state immediately when uncontrolled and invokes `on_change(v)` when non-null.

Example (`ControllableSetter_operator.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

decltype(auto) example(const ControllableSetter<bool>& self, bool v) {
  return self.operator()(v);
}
```

Calls `self.operator()(v)` on a `ControllableSetter<bool>` to apply a new boolean value, updating internal state when the prop is uncontrolled and forwarding the requested change through `on_change` when non-null.

```cpp
template<typename T> struct Controllable {
  T value;
  ControllableSetter<T> set;
};
```

Return struct of `use_controllable_state`:

- `value`: the current `T` value for this render (`prop.value` when controlled, else internal state).
- `set`: a `ControllableSetter<T>` handle to read the latest value (`set.current()`) or request updates (`set(next)`).

Example (`type_Controllable.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

auto example(const Controllable<bool>& value) { return value.value; }
```

Reads `value.value` from a `const Controllable<bool>&` returned by `use_controllable_state` to inspect the active render-time boolean state for driving attributes like `data-state`, conditional portal mounting, or toggle button styling inside a component.

```cpp
template<typename T>
Controllable<T> use_controllable_state(Controlled<T> prop, T default_value, Fn<void(T)> on_change = nullptr,
                                       Site site = Site());
```

Component hook combining an optional parent-controlled `Controlled<T>` prop with internal `use_state(default_value)` storage and an optional `on_change` callback (`nullptr` by default). Updates its internal slot with the latest `prop` and `on_change` on every render and returns `{current_value, setter}`.

Example: `type_Controlled.inc`, above.

```cpp
template<> struct ControllableSetter<Str> {
  Str current() const;
  void operator()(Str v) const;
};
```

Explicit specialization `ControllableSetter<Str>` backed by an owned `StateHandle<String>` so callers can pass transient `Str` slices to `operator()(Str v)` safely.

- `current()` returns a `Str` view of the controlled value or internal `String`, valid until the next mutation or render (empty `Str` if unmounted).
- `operator()(Str v)` returns early if unmounted or `v == current()`. Otherwise copies `v` into the scratch arena before replacing the internal `String` in place (when uncontrolled) and passing the scratch copy to `on_change`, so `v` may safely alias the stored `String` and remains valid during `on_change` even if `on_change` synchronously rerenders or unmounts the component.

Example: `type_ControllableSetter.inc`, above.

```cpp
inline Controllable<Str> use_controllable_state(Controlled<Str> prop, Str default_value,
                                                Fn<void(Str)> on_change = nullptr, Site site = Site());
```

`Str` overload of `use_controllable_state(Controlled<Str> prop, Str default_value, Fn<void(Str)> on_change = nullptr, Site site = Site())`. Stores internal uncontrolled state as an owned `String` initialized from `default_value` via `use_state_with`, and copies the returned `value` into the active render region via `str(...)` (valid until the component renders again). In debug builds, reports an error if `prop` still holds a borrowed caller `String` that was not copied by `Controlled<Str>::own()`.

Example: `type_Controlled.inc`, above.

```cpp
struct PortalProps {
  bool open = true;
  u8 tier = 0;
  Str slot;
};
```

Configuration for `Portal`:

- `open`: boolean driving `data-state` on the layer element (`true` by default). While `false` (for example during an exit animation), the layer applies `pointer-events-none` so pointer input passes through to underlying content.
- `tier`: stacking tier (`0` by default). `0` applies `relative z-0` (dialogs, popovers, menus, tooltips); any non-zero value applies `relative z-10` so higher-tier layers (such as toasts) always paint above every tier-0 layer regardless of open order.
- `slot`: `data-slot` value on the layer element; empty defaults to `"portal"`.

```cpp
template<typename... C> Node* Portal(const PortalProps& p, C&&... children);
```

Inline template builder (creates no component instance) that renders `children...` through `portal` into `Ui::overlay_root` wrapped in a `<div data-overlay-layer="" data-slot="..." data-state="open"|"closed">` stacking context. Within each tier, layers paint in open order; because the layer element itself has zero flow height, children typically position themselves with `fixed` (such as `Modal` or `AnchoredContent`).

Example (`type_PortalProps.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

Node* example() {
  return fragment(
      div("p-4",
             div("rounded-md border border-border bg-card p-3 text-sm text-card-foreground",
                    div("font-medium", "Underlying page"),
                    div("mt-1 text-muted-foreground", "Portal renders in a top-layer stacking context above this card."))),
      Portal(PortalProps{.open = true, .tier = 0, .slot = "banner-portal"},
             div("fixed right-4 bottom-4 rounded-md border border-border bg-popover px-3 py-2 text-sm "
                    "text-popover-foreground shadow-md",
                    "Portalled top-layer card")));
}
```

Renders a normal bordered page card alongside `Portal(PortalProps{.open = true, .tier = 0, .slot = "banner-portal"}, ...)` containing a fixed floating card in the bottom-right corner of the viewport that paints above the underlying page in the top layer.

```cpp
struct LayerOptions {
  bool open = true;
  bool modal = false;
  Fn<void(Event&)> on_escape_key_down;
  Fn<void(Event&)> on_pointer_down_outside;
  Fn<void(Event&)> on_focus_outside;
  Fn<void(Event&)> on_interact_outside;
  Fn<void()> on_dismiss;
};
```

Dismissal and modality options passed to `use_dismissable_layer`:

- `open`: layer is active (dismissable, and modal if `modal` is `true`) only while `true` (`true` by default). Setting `open = false` during an exit animation unregisters the layer immediately so the underlying page becomes interactive right away.
- `modal`: when `true` (`false` by default), sets `Document::modal` to the layer boundary (`[data-overlay-layer]` ancestor if portalled, else the layer element itself), making everything below the topmost open modal layer inert. Toggling `modal` while `open` remains `true` updates the inert boundary on the next `overlays_frame` pass.
- `on_escape_key_down`: capture-phase `KeyDown` callback for `Key::Escape` delivered to the topmost open layer only. Call `e.prevent_default()` to keep the layer open (leaving the original key event unprevented); otherwise the original event is prevented and `on_dismiss` runs.
- `on_pointer_down_outside`: capture-phase `PointerDown` callback when a press lands outside the layer (`target == nullptr` when pressing inert or empty space), followed by `on_interact_outside`; calling `e.prevent_default()` in either suppresses dismissal. Layers below the topmost open modal layer receive no outside pointer notifications.
- `on_focus_outside`: capture-phase `FocusIn` callback when focus moves outside the layer (across all open layers, unless inside a dismissable branch), followed by `on_interact_outside`; calling `e.prevent_default()` in either suppresses dismissal.
- `on_interact_outside`: shared callback run after `on_pointer_down_outside` or `on_focus_outside` on the same per-layer `Event` copy if the document, target (when non-null), and open layer are still alive.
- `on_dismiss`: invoked at most once per user interaction (pointer press or key press) when an unprevented Escape, outside press, or outside focus dismisses the layer.

Example (`type_LayerOptions.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

auto example(Ref<Element*> el, const LayerOptions& o) {
  return use_dismissable_layer(el, o);
}
```

Passes `el` and `LayerOptions` to `use_dismissable_layer(el, o)` inside a component to register a dismissable overlay layer on the document and obtain its `Layer*` handle for scoping nested child overlays with `layer_scope`.

```cpp
struct Layer;
```

Opaque handle (`struct Layer;`) identifying a dismissable layer instance stored in the hooks of the component that called `use_dismissable_layer`. Pass the pointer returned by `use_dismissable_layer` to `layer_scope` so nested overlays opened from within the layer are treated as its children; never dereference or free it directly.

Example (`type_Layer.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

Node* example() {
  Ref<Element*> panel = use_ref<Element*>(nullptr);
  Layer* layer = use_dismissable_layer(panel, LayerOptions{.open = true});
  return layer_scope(layer,
      div("rounded-md border border-border bg-popover p-3 text-sm text-popover-foreground shadow-sm",
             div("font-medium", "Parent dismissable layer"),
             div("mt-1 text-muted-foreground",
                    "Nested overlays rendered inside layer_scope count as inside this layer."))
          ->ref(panel));
}
```

Creates a dismissable layer with `use_dismissable_layer` attached to a panel ref and renders the card inside `layer_scope(layer, ...)` so any child popovers, menus, or dialogs opened from inside register as children of the parent layer.

```cpp
Layer* use_dismissable_layer(Ref<Element*> el, const LayerOptions& o, Site site = Site());
```

Component hook registering `el` as a dismissable layer in a layout effect while `o.open` is `true` and unregistering it when `o.open` becomes `false` or the component unmounts. Returns the component's `Layer*` handle (`nullptr` only if the internal ref slot is unavailable).

- **Stacking order**: inserts the layer immediately below any already-registered descendant layers (because child layout effects run before parent layout effects when mounted together), keeping bottom-to-top parent-before-child order.
- **Nested layer containment**: determines which layer an event target belongs to via the component tree (`context_at(target, kLayerContext)`, across portals) falling back to DOM containment, so clicks and focus moves inside a child `layer_scope` count as inside the parent even before the child registers or while the child animates out.

Example: `type_LayerOptions.inc`, above.

```cpp
template<typename... C> Node* layer_scope(Layer* layer, C&&... children);
```

Inline template helper wrapping `provide(kLayerContext, layer, children...)` so dismissable layers and focus scopes mounted inside `children...` know `layer` is their parent. Events targeting inside a child layer do not trigger outside dismissal or trapped focus pull-back on ancestor layers.

Example: `type_Layer.inc`, above.

```cpp
void use_dismissable_branch(Ref<Element*> el, Site site = Site());
```

Component hook registering `el` in a layout effect (and removing it on unmount) as a dismissable branch. Pointer presses and focus moves inside `el`'s subtree are treated as inside every open dismissable layer and excluded from trapping focus scope refocus, so interacting with a toast viewport does not dismiss an open popover, menu, or dialog.

Example (`use_dismissable_branch.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

auto example(Ref<Element*> el) {
  return use_dismissable_branch(el);
}
```

Calls `use_dismissable_branch(el)` inside a floating container component such as a toast viewport so clicking or moving focus into `el`'s subtree does not dismiss open dialogs, popovers, or menus on the same document.

```cpp
struct FocusScopeOptions {
  bool active = true;
  bool trapped = false;
  bool loop = false;
  Ref<Element*> initial_focus;
  Ref<Element*> return_focus;
  Ref<Element*> anchor;
  Fn<void(Event&)> on_mount_auto_focus;
  Fn<void(Event&)> on_unmount_auto_focus;
};
```

Options passed to `use_focus_scope`:

- `active`: manages focus while `true` (`true` by default). Activating records the current `doc->focus` (if outside `container`) as the fallback return target and queues initial auto-focus; deactivating removes the scope, cancels its pending focus moves, runs `on_unmount_auto_focus`, and queues focus return unless prevented.
- `trapped`: while `true` (`false` by default) and this scope is the newest active scope on the stack, prevents default on capture-phase `PointerDown` outside the scope (and outside child layers and dismissable branches) to keep focus inside, queues refocus (to the last focused element inside the container if still contained and focusable, else the first tabbable descendant, else `container`) if `FocusIn` escapes outside, and stops `Tab` / `Shift+Tab` at the scope's edges unless `loop` is also `true`.
- `loop`: when `true` (`false` by default), `Tab` past the last tabbable inside `container` wraps to the first tabbable and `Shift+Tab` before the first wraps to the last (staying put if no descendant is tabbable).
- `initial_focus`: preferred element focused on activation if non-null and focusable. When unset or unfocusable, focuses the first tabbable descendant whose tag is not `Tag::A`, falling back to `container` itself (give `container` `->tab_index(-1)` so it can receive focus). Skipped if focus is already inside `container` or a child layer.
- `return_focus`: explicit target to restore focus to on deactivation (overrides the element that had focus on activation). Return only fires if focus is currently null or still inside `container` (or a child layer); if the user already moved focus elsewhere, it stays there.
- `anchor`: focus-guard trigger element used only when `!loop && !trapped` (non-trapping portalled content). `Tab` from `anchor` moves into the scope's first tabbable (or focusable `container`), `Shift+Tab` from the scope's start returns to `anchor`, and `Tab` past the scope's end moves to the next non-inert tabbable after `anchor` in tree order (skipping `container`'s subtree; positive `tab_index` values are not ordered first by this guard walk).
- `on_mount_auto_focus`: runs in `overlays_frame` before initial focus moves (`EventType::Focus`, `target = container`); call `e.prevent_default()` to leave focus where it is.
- `on_unmount_auto_focus`: runs synchronously during deactivation (`EventType::Focus`, `target = container` or `nullptr` if already destroyed); call `e.prevent_default()` to suppress queued focus return. Set state or prevent default here rather than moving focus directly during unmount.

```cpp
void use_focus_scope(Ref<Element*> container, const FocusScopeOptions& o, Site site = Site());
```

Component hook managing keyboard focus within `container` while `o.active` is `true`, activating and deactivating in a layout effect keyed on `o.active`. Active scopes form a LIFO stack where only the newest active scope handles `Tab` interception, pointer focus retention, and trapped pull-back; deactivating restores control to the previous active scope. Actual focus moves (initial auto-focus, focus return, and trapped refocus) execute in `overlays_frame` after layout effects finish.

Example (`type_FocusScopeOptions.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

auto example(Ref<Element*> container, const FocusScopeOptions& o) {
  return use_focus_scope(container, o);
}
```

Calls `use_focus_scope(container, o)` inside an overlay component to register the container's focus scope, activating initial auto-focus, keyboard tab looping or edge trapping, outside-pointer focus retention, and focus restoration when the overlay closes.

```cpp
void tabbable_edges(Element* root, Element** first, Element** last);
```

Walks `root`'s subtree in tree order (`root` itself excluded) and writes the first and last tabbable descendants into `*first` and `*last` (`first` and `last` must be non-null; both are set to `nullptr` if `root` is `nullptr` or contains no tabbable descendants). Skips unstyled and `Display::None` subtrees, elements with `Visibility != Visibility::Visible` or `StateDisabled`, elements with `tab_index < -1`, and elements with `tab_index == -1` unless natively focusable (`Tag::Button`, `Tag::Input`, `Tag::TextArea`, or `Tag::A` with an `"href"` attribute). Note `tabbable_edges` does not filter `StateInert`; `use_focus_scope`'s internal `Tab` edge walk skips `StateInert` subtrees separately.

Example (`tabbable_edges.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

auto example(Element* root, Element** first, Element** last) {
  return tabbable_edges(root, first, last);
}
```

Calls `tabbable_edges(root, first, last)` on an overlay container to locate its first and last tabbable descendant elements in tree order for custom keyboard focus wrapping, edge detection, or automated focus tests.

```cpp
struct ModalProps {
  bool open = true;
  Str backdrop;
  Str backdrop_slot = "overlay";
  Ref<Element*> backdrop_ref;
  PortalProps portal;
  LayerOptions layer;
  FocusScopeOptions focus;
};
```

Configuration for `Modal`:

- `open`: open state (`true` by default); propagates to `portal.open`, `layer.open`, `focus.active`, and `data-state` on both backdrop and content.
- `backdrop`: utility classes for the optional backdrop `<div>` painted beneath the content (empty by default, rendering no backdrop).
- `backdrop_slot`: `data-slot` value on the backdrop element (`"overlay"` by default).
- `backdrop_ref`: optional `Ref<Element*>` attached to the backdrop element when it animates out with its own `use_presence` hook.
- `portal`: `PortalProps` forwarded to `Portal` (its `open` field is overridden by `ModalProps::open`).
- `layer`: `LayerOptions` forwarded to `use_dismissable_layer` (`open` is overridden by `ModalProps::open` and `modal` is forced to `true`).
- `focus`: `FocusScopeOptions` forwarded to `use_focus_scope` (`active` is overridden by `ModalProps::open`, and `trapped` and `loop` are forced to `true`).

```cpp
template<typename... C> LibraryNode<detail::Modal> Modal(const ModalProps& p, C&&... children);
```

Direct-call `LibraryComponent` (`Modal(p, content)`) combining `Portal`, an optional backdrop `<div>`, a modal `use_dismissable_layer`, a trapped looping `use_focus_scope`, and `layer_scope`. Takes the first non-null child: clones an element node (or wraps any non-element child in an unstyled `div`), sets `data-state`, reuses the child's existing `Ref<Element*>` if present or attaches an internal ref, and sets `tab_index(-1)` if the child has no explicit `tab_index` so the focus scope can focus the box itself when no descendant is tabbable.

Example (`type_ModalProps.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

Node* example() {
  return fragment(
      div("p-4",
             div("rounded-md border border-border bg-card p-3 text-sm text-muted-foreground",
                    "Background content becomes inert while the modal layer is open.")),
      Modal(ModalProps{.open = true, .backdrop = "fixed inset-0 bg-black/50", .backdrop_slot = "dialog-overlay"},
            div("fixed top-1/2 left-1/2 w-72 -translate-x-1/2 -translate-y-1/2 rounded-lg border border-border "
                   "bg-background p-4 text-sm text-foreground shadow-lg",
                   div("font-medium", "Confirm archive"),
                   div("mt-1 text-muted-foreground", "Shown inside a modal layer with trapped focus."))));
}
```

Renders a background page card underneath an open `Modal` with a semi-transparent `bg-black/50` backdrop and a centered dialog card. While open, the background card is inert and focus is trapped inside the modal card.

```cpp
enum class AnchoredAlign : u8 {
  Start, Center, End
};
```

Alignment of floating content along the anchor edge perpendicular to `Side`:

- `AnchoredAlign::Start`: aligns the floating content's start edge with the anchor's start edge (left on `SideTop` / `SideBottom` in LTR, right in RTL; top on `SideLeft` / `SideRight`).
- `AnchoredAlign::Center`: centers the floating content along the anchor edge.
- `AnchoredAlign::End`: aligns the floating content's end edge with the anchor's end edge (right on `SideTop` / `SideBottom` in LTR, left in RTL; bottom on `SideLeft` / `SideRight`).

Example (`type_AnchoredAlign.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

auto example() {
  return align_name(AnchoredAlign::Start);
}
```

Calls `align_name(AnchoredAlign::Start)` to obtain the lowercase `"start"` string, matching the `data-align` attribute written onto anchored floating content after `compute_placement` resolves logical alignment along the chosen side of the anchor element.

```cpp
Str side_name(Side s);
```

Converts a `Side` value (`ui/style.h`) into its lowercase `data-side` attribute string: `"top"` (`SideTop`), `"right"` (`SideRight`), `"bottom"` (`SideBottom`), or `"left"` (`SideLeft`), falling back to `"bottom"` for any out-of-range enum value.

Example (`side_name.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

auto example() {
  return side_name(Side::SideTop);
}
```

Calls `side_name(Side::SideTop)` to obtain the lowercase `"top"` string, matching the `data-side` attribute published by `AnchoredContent` and `AnchoredArrow` so CSS utility selectors can drive side-specific slide animations and arrow rotation.

```cpp
Str align_name(AnchoredAlign a);
```

Converts an `AnchoredAlign` value into its lowercase `data-align` attribute string: `"start"` for `AnchoredAlign::Start`, `"center"` for `AnchoredAlign::Center`, and `"end"` for `AnchoredAlign::End` (falling back to `"center"` for out-of-range values).

Example: `type_AnchoredAlign.inc`, above.

```cpp
struct Insets {
  f32 top = 0, right = 0, bottom = 0, left = 0;
  constexpr Insets() = default;
  constexpr Insets(f32 all);
  constexpr Insets(f32 t, f32 r, f32 b, f32 l);
  bool operator==(const Insets&) const = default;
};
```

Four-sided inset padding in logical pixels (`top`, `right`, `bottom`, `left`, all `0` by default), used for collision padding in `PlacementInput::padding` and `AnchoredProps::collision_padding`. Provides default construction, uniform `Insets(f32 all)`, and explicit `Insets(f32 t, f32 r, f32 b, f32 l)`.

```cpp
// Insets member
bool operator==(const Insets&) const = default;
```

Defaulted memberwise floating-point equality comparing `top`, `right`, `bottom`, and `left` in order, returning `true` only when all four inset edges compare equal so `AnchoredContent` can detect collision-padding changes between frames.

Example (`type_Insets.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

bool example() {
  Insets uniform(8);
  Insets explicit_sides(8, 8, 8, 8);
  return uniform == explicit_sides;
}
```

Constructs a uniform `Insets(8)` and an explicit four-sided `Insets(8, 8, 8, 8)` padding value and compares them with `operator==`, confirming all four edges match identically and returning `true`.

```cpp
struct PlacementInput {
  Rect anchor;
  Rect anchor_clip = {-1e7f, -1e7f, 1e7f, 1e7f};
  V2 floating;
  Rect boundary;
  Side side = SideBottom;
  AnchoredAlign align = AnchoredAlign::Center;
  f32 side_offset = 0;
  f32 align_offset = 0;
  bool avoid_collisions = true;
  Insets padding;
  bool sticky_always = false;
  bool hide_when_detached = false;
  bool arrow = false;
  V2 arrow_size;
  V2 arrow_client;
  f32 arrow_padding = 0;
  f32 dpr = 1;
  bool rtl = false;
};
```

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

Example (`type_PlacementInput.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

Placement example() {
  PlacementInput in;
  in.anchor = {130, 150, 230, 182};
  in.floating = {180, 96};
  in.boundary = {0, 0, 360, 200};
  in.side = SideBottom;
  in.align = AnchoredAlign::Center;
  in.side_offset = 6;
  in.padding = Insets(8);
  return compute_placement(in);
}
```

Builds a `PlacementInput` for a 100 x 32 px anchor near the bottom of a 360 x 200 px boundary (`{130, 150, 230, 182}`) with a 180 x 96 px floating panel, `SideBottom`, `side_offset = 6`, and `Insets(8)` collision padding, then calls `compute_placement(in)` (which flips to `SideTop` where the panel fits).

```cpp
struct Placement {
  V2 pos;
  Side side = SideBottom;
  AnchoredAlign align = AnchoredAlign::Center;
  f32 arrow_offset = 0;
  bool arrow_hidden = true;
  f32 available_width = 0, available_height = 0;
  f32 origin_x = 0, origin_y = 0;
  bool origin_x_pct = false, origin_y_pct = false;
  bool anchor_hidden = false;
};
```

Geometric result returned by `compute_placement`:

- `pos`: top-left position of the floating content in window logical pixels, rounded to device pixels (`floorf(v * dpr + 0.5f) / dpr`).
- `side` (`SideBottom` default) and `align` (`AnchoredAlign::Center` default): resolved side after flipping and logical alignment (restored from RTL mirroring).
- `arrow_offset` (`0`): arrow start coordinate along the content edge in its containing block's padding box; `arrow_hidden` (`true` by default): `true` when `in.arrow` is `false` or the clamped arrow cannot point at the anchor's center.
- `available_width`, `available_height` (`0`): remaining room inside `boundary` inset by `padding` at the chosen placement.
- `origin_x`, `origin_y`, `origin_x_pct`, `origin_y_pct`: CSS transform origin. When `arrow_hidden` is `false`, sits at the arrow tip (`arrow_offset + arrow_len / 2` in px along the cross axis with `origin_*_pct == false`, and `-arrow_h` for `SideBottom`/`SideRight` or `floating + arrow_h` for `SideTop`/`SideLeft` along the main axis). When `arrow_hidden` is `true`, sits on the anchor-facing edge of the floating box (`0%`, `50%`, or `100%` along the cross axis with `origin_*_pct == true`, and `0` for `SideBottom`/`SideRight` or `floating` for `SideTop`/`SideLeft` along the main axis).
- `anchor_hidden` (`false`): `true` when `hide_when_detached` is enabled and `anchor` has no overlap with `intersect(anchor_clip, boundary)` inset by `padding`.

Example (`type_Placement.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

auto example(const Placement& value) { return value.pos; }
```

Reads `value.pos` from a `const Placement&` result returned by `compute_placement` to obtain the device-pixel-rounded top-left logical coordinates where floating content should be placed relative to the window viewport.

```cpp
Placement compute_placement(const PlacementInput& in);
```

Pure deterministic layout math implementing the five-step floating placement pipeline (with up to 50 reset retries when flipping or adjusting for small-anchor arrows):

1. **Offset**: shifts away from `anchor` by `side_offset + (arrow ? arrow_size.y : 0)` on the main axis and by `align_offset` away from the aligned edge on the cross axis (`Start`/`End` only).
2. **Shift** (when `avoid_collisions`): clamps along the side inside `boundary` inset by `padding`, and unless `sticky_always` is `true`, clamps against the anchor's bounds so content stays attached to its anchor.
3. **Flip** (when `avoid_collisions`): tests candidate placements (`2` candidates for `Center`, `4` for `Start`/`End` varying side and alignment). Accepts the first zero-overflow candidate; if all overflow, chooses the first candidate fitting on its main side with least primary alignment overflow, or else the candidate with the smallest sum of positive overflows.
4. **Available size**: calculates `available_width` and `available_height` inside `boundary` inset by `padding`.
5. **Arrow** (when `arrow`): centers the arrow on the anchor clamped within `[pad, client - arrow_len - pad]` (`pad = min(arrow_padding, client / 2 - arrow_len / 2 - 1)`). If a non-center alignment against a narrow anchor clamps the arrow, shifts the floating box once and restarts the pipeline.

Finally rounds `pos` to `dpr`, computes the transform origin, and evaluates `anchor_hidden` when `hide_when_detached` is `true`.

Example: `type_PlacementInput.inc`, above.

```cpp
enum AnchoredVar : u8 {
  AnchoredVarOrigin, AnchoredVarAvailableWidth, AnchoredVarAvailableHeight,
  AnchoredVarAnchorWidth, AnchoredVarAnchorHeight, AnchoredVarCount
};
```

Unscoped `u8` enum indexing the five CSS custom properties `AnchoredContent` can publish on its wrapper (with sentinel `AnchoredVarCount = 5`):

- `AnchoredVarOrigin` (`0`): `--ui-anchored-transform-origin` and `--ui-<name>-content-transform-origin`.
- `AnchoredVarAvailableWidth` (`1`): `--ui-anchored-available-width` and `--ui-<name>-content-available-width`.
- `AnchoredVarAvailableHeight` (`2`): `--ui-anchored-available-height` and `--ui-<name>-content-available-height`.
- `AnchoredVarAnchorWidth` (`3`): `--ui-anchored-anchor-width` and `--ui-<name>-trigger-width`.
- `AnchoredVarAnchorHeight` (`4`): `--ui-anchored-anchor-height` and `--ui-<name>-trigger-height`.

The named `--ui-<name>-*` aliases are published only when `AnchoredProps::name` is non-empty (truncated to 47 bytes if longer). Only variables actually read by the wrapper or its descendants (detected via style variable-read bloom filters) are published, preventing unnecessary rerenders when scrolling unused variables.

Example (`type_AnchoredVar.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

constexpr auto example = AnchoredVar::AnchoredVarOrigin;
```

References `AnchoredVar::AnchoredVarOrigin` as a `constexpr` enum value identifying the transform-origin variable slot published on the wrapper as `--ui-anchored-transform-origin` and any named `--ui-<name>-content-transform-origin` alias whenever descendant styles read that custom property.

```cpp
struct AnchoredProps {
  Ref<Element*> anchor;
  bool virtual_anchor = false;
  Rect anchor_rect;
  Side side = SideBottom;
  AnchoredAlign align = AnchoredAlign::Center;
  f32 side_offset = 0;
  f32 align_offset = 0;
  bool avoid_collisions = true;
  Insets collision_padding;
  Ref<Element*> collision_boundary;
  bool sticky_always = false;
  bool hide_when_detached = false;
  f32 arrow_padding = 0;
  Str name;
  Str dir;
};
```

Configuration for `AnchoredContent`:

- `anchor`: `Ref<Element*>` to the trigger element (ignored when `virtual_anchor` is `true`).
- `virtual_anchor` (`false`) and `anchor_rect`: when `true`, positions against `anchor_rect` in window logical pixels (such as a context menu's pointer coordinates) clipped against the viewport instead of an element.
- `side` (`SideBottom`), `align` (`AnchoredAlign::Center`), `side_offset` (`0`), `align_offset` (`0`), `avoid_collisions` (`true`), `collision_padding` (`Insets{}`), `sticky_always` (`false`), `hide_when_detached` (`false`), `arrow_padding` (`0`): forwarded to `PlacementInput`.
- `collision_boundary`: optional `Ref<Element*>` whose border box is intersected with the viewport to form the collision boundary.
- `name`: component name (`"popover"`, `"tooltip"`, `"select"`, `"dropdown-menu"`, etc.) for publishing `--ui-<name>-*` CSS variables alongside the generic `--ui-anchored-*` variables.
- `dir`: explicit `"rtl"`, `"ltr"`, or `"auto"` written as the wrapper's `dir` attribute; when empty, falls back to `kDirectionContext`, otherwise inherits from the document.

```cpp
template<typename... C> LibraryNode<detail::AnchoredContent> AnchoredContent(const AnchoredProps& p, C&&... children);
```

Direct-call `LibraryComponent` (`AnchoredContent(p, content)`) that positions floating content against an anchor inside a fixed wrapper (`<div data-ui-anchored-content-wrapper>`).

- **DOM output**: clones the first non-null child element node (or wraps any non-element child in an unstyled `div`) with `data-side` and `data-align`, sets `data-detached` (applying `invisible pointer-events-none`) when `hide_when_detached` clips the anchor away, publishes only read CSS variables, and provides arrow context to descendant `AnchoredArrow` components.
- **Frame updates**: `overlays_frame` updates mounted anchored wrappers in newest-first order (plus follow-up rounds when an anchor resides inside another anchored wrapper). It skips measurement whenever viewport, scale, options, variable reads, and ancestor `DirtyPaint` flags are unchanged; when only position changes, it updates `Element::offset` directly (paint-only, no rerender or relayout) and rerenders only when `data-side`, `data-align`, arrow visibility, detached state, or published variable values change.

Example (`type_AnchoredProps.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

Node* example() {
  Ref<Element*> trigger = use_ref<Element*>(nullptr);
  return fragment(
      div("flex w-full justify-center pt-4",
             el(Tag::Button,
                   "rounded-md border border-border bg-background px-3 py-1.5 text-sm font-medium text-foreground",
                   "Display options")
                 ->ref(trigger)),
      Portal({},
             AnchoredContent(AnchoredProps{.anchor = trigger,
                                           .side = SideBottom,
                                           .align = AnchoredAlign::Center,
                                           .side_offset = 6,
                                           .name = "popover"},
                             div("w-60 rounded-md border border-border bg-popover p-3 text-sm "
                                    "text-popover-foreground shadow-md",
                                    div("font-medium", "Anchored panel"),
                                    div("mt-1 text-muted-foreground", "Positioned 6 px below the trigger.")))));
}
```

Renders a `Display options` trigger button holding a `Ref<Element*>` and a portalled `AnchoredContent` popover positioned 6 px below it (`side = SideBottom`, `align = AnchoredAlign::Center`, `side_offset = 6`, `name = "popover"`), shifting to remain inside the viewport boundary.

```cpp
struct AnchoredArrowProps {
  Str classes;
};
```

Configuration for `AnchoredArrow`:

- `classes`: utility classes for the inner arrow `<div>` (for example a rotated square matching a tooltip's background). When empty (default), `AnchoredArrow` renders a built-in `10 x 5` px triangle filled with `currentColor` (`bg-current`).

```cpp
template<typename... C> LibraryNode<detail::AnchoredArrow> AnchoredArrow(const AnchoredArrowProps& p, C&&... children);
```

Direct-call `LibraryComponent` (`AnchoredArrow(p)`) rendered inside `AnchoredContent`'s content subtree. Registers its `<span data-side="...">` wrapper with the enclosing `AnchoredContent` in a layout effect so `compute_placement` accounts for the arrow's size, centers it on the anchor along the facing content edge, rotates it to match `data-side` (`180` deg on `bottom`, `90` deg on `right`, `-90` deg on `left`), and adds `data-hidden` (`invisible`) whenever the arrow cannot point at the anchor.

Example (`type_AnchoredArrowProps.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

Node* example() {
  Ref<Element*> trigger = use_ref<Element*>(nullptr);
  return fragment(
      div("flex w-full justify-center pt-4",
             el(Tag::Button,
                   "rounded-md border border-border bg-background px-3 py-1.5 text-sm font-medium text-foreground",
                   "Export")
                 ->ref(trigger)),
      Portal({},
             AnchoredContent(AnchoredProps{.anchor = trigger, .side = SideBottom, .side_offset = 0},
                 div("relative rounded-md bg-foreground px-3 py-1.5 text-xs text-background shadow-sm",
                        txt("", "Export document (Ctrl+E)"),
                        AnchoredArrow(AnchoredArrowProps{.classes = "size-2.5 translate-y-[calc(-50%_-_2px)] rotate-45 "
                                                              "rounded-[2px] bg-foreground"})))));
}
```

Renders an `Export` trigger button with a portalled `AnchoredContent` bubble labeled `Export document (Ctrl+E)` and an `AnchoredArrow` styled with a rotated `bg-foreground` square pointing directly up at the center of the trigger button.

```cpp
struct MenuNavOptions {
  Str role = "menuitem";
  bool loop = true;
  bool horizontal = false;
  bool typeahead = true;
  bool rtl = false;
};
```

Options for `menu_key`:

- `role`: required `"role"` attribute value on navigable items (`"menuitem"` by default); when empty, matches any focusable non-disabled descendant.
- `loop`: wraps from last item to first and first to last on arrow navigation (`true` by default).
- `horizontal`: uses `ArrowRight` / `ArrowLeft` instead of `ArrowDown` / `ArrowUp` (`false` by default).
- `typeahead`: enables prefix search on `EventType::Text` events (`true` by default).
- `rtl`: when `true` and `horizontal` is `true`, reverses forward and backward arrow keys so `ArrowLeft` moves forward (`false` by default).

Example (`type_MenuNavOptions.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

auto example(const MenuNavOptions& value) { return value.role; }
```

Reads `value.role` from a `const MenuNavOptions&` (defaulting to `"menuitem"`) to inspect which ARIA item role attribute `menu_key` filters on when discovering navigable focusable descendants inside a menu container.

```cpp
bool menu_key(Document* doc, Element* root, Event& e, u64 now, const MenuNavOptions& o = {});
```

Keyboard roving-focus and typeahead handler for menus and lists (`doc` must be non-null; returns `false` immediately if `root` is `nullptr` or `e.prevented`). Call from the menu container's `KeyDown` and `Text` handlers, passing `Ui::now()` as `now`.

- **Navigable items**: walks rendered (`style != nullptr` and `Display != Display::None`) descendants of `root` matching `o.role` (if non-empty) that satisfy `is_focusable` and are not disabled (`StateDisabled`, `"data-disabled"`, or `aria-disabled="true"`).
- **KeyDown handling**: ignores events with Ctrl, Alt, or Super modifiers. Handles arrow keys (`Down`/`Up`, or `Right`/`Left` when `horizontal`, flipped by `rtl`), `Home`/`PageUp` (first item), and `End`/`PageDown` (last item): calls `e.prevent_default()`, clears the typeahead buffer, and moves focus via `focus_into_view(doc, item, root)`. On `Enter`, `KpEnter`, or `Space` (when not mid-typeahead), dispatches a synthetic left `EventType::Click` to non-native items; `Tag::Button` and `Tag::A` with `"href"` return `false` so `ui/events.h` handles native activation.
- **Typeahead (`Text` events)**: when `o.typeahead` is `true` and `e.text` is non-empty, appends up to `32` bytes into the per-document buffer (resetting after `1,000,000,000` ns = 1 second or when `root` changes), calls `e.prevent_default()`, and focuses the next item whose subtree text (ignoring leading spaces, tabs, and newlines) matches ASCII case-insensitively. Repeating a single Unicode scalar cycles through matching items starting with that character, skipping the currently focused item.
- **Re-entrancy**: does not read `o` after moving focus, so focus handlers that unmount the menu or destroy `o`'s owner are safe.

Example (`menu_key.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

auto example(Document* doc, Element* root, Event& e) {
  return menu_key(doc, root, e, 1);
}
```

Forwards a keyboard or text `Event& e` to `menu_key(doc, root, e, 1)` with default `MenuNavOptions` (`role = "menuitem"`, `loop = true`, vertical arrow navigation, and typeahead enabled) and returns whether the event was handled.

```cpp
struct OverlayStats {
  u32 layers = 0;
  u32 scopes = 0;
  u32 anchored_overlays = 0;
  u64 placements = 0;
};
```

Diagnostic snapshot returned by `overlay_stats(doc)`:

- `layers`: count of currently open dismissable layers.
- `scopes`: count of currently active focus scopes.
- `anchored_overlays`: count of currently mounted `AnchoredContent` instances.
- `placements`: cumulative number of `compute_placement` runs executed on `doc` since overlay state was initialized.

Example (`type_OverlayStats.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

auto example(const OverlayStats& value) { return value.layers; }
```

Reads `value.layers` from a `const OverlayStats&` snapshot returned by `overlay_stats` to inspect how many dismissable overlay layers are currently open on the document for diagnostics or automated tests.

```cpp
OverlayStats overlay_stats(const Document* doc);
```

Returns an `OverlayStats` snapshot for `doc` (`doc` must be non-null) in O(1) time. Returns a zero-initialized `OverlayStats` without allocating if no overlay primitive has initialized state on `doc` yet.

Example (`overlay_stats.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

auto example(const Document* doc) {
  return overlay_stats(doc);
}
```

Calls `overlay_stats(doc)` on a `const Document*` to snapshot the document's active dismissable layer count, active focus scope count, mounted anchored overlay count, and cumulative placement computation counter without allocating.

```cpp
inline const Context<Layer*> kLayerContext;
```

Tree context (`iw::ui::overlay::kLayerContext`, default `nullptr`) holding the `Layer*` of the nearest enclosing `layer_scope` in the component tree (propagated across portals). Read by `use_dismissable_layer` to establish parent-child layer relationships and by `context_at` during outside-dismissal and trapped-focus containment checks.

Example (`kLayerContext.inc`):

```cpp
#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

Layer* example() { return use_context(kLayerContext); }
```

Calls `use_context(kLayerContext)` inside a component to obtain the `Layer*` handle of the nearest enclosing `layer_scope`, returning `nullptr` when the component is not rendered inside a dismissable layer scope.
