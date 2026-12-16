# `ui/components/tooltip.h`

Floating text tooltip anchored to a trigger element (`TooltipProvider`, `Tooltip`, `TooltipTrigger`, and `TooltipContent`), built on the overlay primitives in `ui/overlay.h`.

Wrap a toolbar or application once in `TooltipProvider({...}, ...)` to share hover-open delays and skip-delay windows across sibling tooltips; a `Tooltip` mounted outside any provider falls back to its own local defaults (`delay_duration = 0`, `skip_delay_duration = 300`, `disable_hoverable_content = false`). Each `Tooltip` coordinates one `TooltipTrigger` and one `TooltipContent`: moving the pointer over the trigger opens the tooltip after `delay_duration` (or immediately during the provider's `skip_delay_duration` window after another tooltip closes), and non-pointer keyboard focus opens it immediately. Opening any tooltip closes any other currently open tooltip on the UI thread.

`TooltipContent` portals into the top layer through `overlay::Portal` and `overlay::AnchoredContent` (`name = "tooltip"`, publishing `--ui-tooltip-content-transform-origin` and related sizing variables) with a rotated square arrow (`overlay::AnchoredArrow`). By default, tooltips are hoverable: leaving the trigger or content constructs a pointer grace polygon (`grace_area_to`) between them so the pointer can cross without closing, and suppresses other triggers under the same provider while in transit. Pressing or clicking the trigger, blurring it, pressing `Escape`, pressing the pointer outside, or scrolling a container holding the trigger closes the tooltip.

Public signatures share core UI types `Node`, `Str`, `Fn`, `Event`, `f32`, `f64`, `Side` (`ui/style.h`), `overlay::Controlled`, `overlay::AnchoredAlign`, and `overlay::Insets` (`ui/overlay.h`). The rendered example below also uses `div`, `el`, `Tag::P`, `icon`, `icons::Save` (`ui/icons.h`), `Button`, and `ButtonVariant` (`ui/components/button.h`).

```cpp
struct TooltipProviderProps {
  f64 delay_duration = 0;
  f64 skip_delay_duration = 300;
  bool disable_hoverable_content = false;
};
```

Configuration for `TooltipProvider`:

- `delay_duration` (`f64`, `0`): milliseconds the pointer must rest over a trigger before opening its tooltip when not in the skip-delay window.
- `skip_delay_duration` (`f64`, `300`): milliseconds after a tooltip closes during which moving to another tooltip under the same provider opens it immediately (`data-state="instant-open"`); `0` or negative disables skip-delay.
- `disable_hoverable_content` (`bool`, `false`): when `true`, leaving a trigger closes its tooltip immediately instead of building a pointer grace polygon to the content.

```cpp
struct TooltipProps {
  overlay::Controlled<bool> open;
  bool default_open = false;
  Fn<void(bool open)> on_open_change;
  f64 delay_duration = -1;
  overlay::Controlled<bool> disable_hoverable_content;
};
```

Configuration for `Tooltip`:

- `open` (`overlay::Controlled<bool>`, unset): when set, controls open state externally; interactions invoke `on_open_change` without mutating internal state.
- `default_open` (`bool`, `false`): initial open state at mount when `open` is unset.
- `on_open_change` (`Fn<void(bool open)>`, empty): invoked when open state changes (or requests a change in controlled mode), after updating provider skip-delay state and closing any other open tooltip.
- `delay_duration` (`f64`, `-1`): when `>= 0`, overrides the enclosing `TooltipProvider`'s `delay_duration` for this tooltip; negative values inherit the provider's delay (or `0` ms outside a provider).
- `disable_hoverable_content` (`overlay::Controlled<bool>`, unset): when set, overrides the enclosing `TooltipProvider`'s `disable_hoverable_content` setting for this tooltip.

```cpp
struct TooltipTriggerProps {
  Str classes;
};
```

Configuration for `TooltipTrigger`:

- `classes` (`Str`, empty): utility classes applied to the fallback `<button>` created when `TooltipTrigger` does not wrap a single element child. When wrapping a single element child (such as a `Button`), `TooltipTrigger` clones that child and preserves its own classes and any existing `data-slot`.

```cpp
struct TooltipContentProps {
  Str classes;
  Side side = SideTop;
  overlay::AnchoredAlign align = overlay::AnchoredAlign::Center;
  f32 side_offset = 0;
  f32 align_offset = 0;
  bool avoid_collisions = true;
  overlay::Insets collision_padding;
  bool sticky_always = false;
  bool hide_when_detached = false;
  f32 arrow_padding = 0;
  Str aria_label;
  Fn<void(Event&)> on_escape_key_down;
  Fn<void(Event&)> on_pointer_down_outside;
};
```

Configuration for `TooltipContent`:

- `classes` (`Str`, empty): extra utility classes merged after `kTooltipContent` (inverted `bg-foreground text-background` rounded pill with `text-xs`, `px-3 py-1.5`, and fade/zoom/slide enter and exit animations).
- `side` (`Side`, `SideTop`): preferred side of the trigger (`SideTop`, `SideRight`, `SideBottom`, or `SideLeft`).
- `align` (`overlay::AnchoredAlign`, `overlay::AnchoredAlign::Center`): alignment along the chosen side (`Start`, `Center`, or `End`).
- `side_offset` (`f32`, `0`): distance in pixels between the trigger and the tooltip content.
- `align_offset` (`f32`, `0`): pixel offset along the alignment axis.
- `avoid_collisions` (`bool`, `true`): shifts or flips the tooltip to keep it inside the viewport.
- `collision_padding` (`overlay::Insets`, all `0`): viewport edge inset in pixels for collision checks.
- `sticky_always` (`bool`, `false`): keeps shifting the tooltip into view even past the trigger's bounds.
- `hide_when_detached` (`bool`, `false`): hides the tooltip when its trigger is scrolled or clipped out of view.
- `arrow_padding` (`f32`, `0`): minimum pixel distance between the arrow and the edges of the tooltip content.
- `aria_label` (`Str`, empty): when non-empty, places `role="tooltip"` and the `aria-describedby` target ID on a visually hidden `<span class="sr-only">` holding `aria_label` instead of on the outer content `<div>`.
- `on_escape_key_down` (`Fn<void(Event&)>`, empty): invoked when `Escape` is pressed while open; call `e.prevent_default()` to keep the tooltip open.
- `on_pointer_down_outside` (`Fn<void(Event&)>`, empty): invoked on a pointer press outside the tooltip while open; call `e.prevent_default()` to keep the tooltip open. Moving focus outside does not dismiss the content directly (`on_focus_outside` prevents default), though blurring the trigger closes it.

```cpp
template<typename... C> LibraryNode<detail::TooltipProvider> TooltipProvider(const TooltipProviderProps& p, C&&... children);
```

Stateful component (`TooltipProvider({...}, children...)`) that owns shared skip-delay timer state and provides `delay_duration` and `disable_hoverable_content` to descendant `Tooltip` components via context. Clears any pending skip-delay timer on unmount.

```cpp
template<typename... C> LibraryNode<detail::Tooltip> Tooltip(const TooltipProps& p, C&&... children);
```

Stateful component (`Tooltip({...}, trigger, content)`) that owns the open state (`overlay::use_controllable_state`), open delay timer, generated `aria-describedby` content ID, and trigger/content refs, providing them through context. Outside a `TooltipProvider`, allocates its own local provider state with `0` ms open delay and `300` ms skip delay. Clears pending timers on unmount.

```cpp
template<typename... C> LibraryNode<detail::TooltipTrigger> TooltipTrigger(const TooltipTriggerProps& p, C&&... children);
```

Stateful component (`TooltipTrigger({...}, child)`) inside a `Tooltip`. Clones a single element child (keeping its classes and `data-slot`) or wraps text/multiple children in a fallback `<button>` (without `type="button"`), setting `data-slot="tooltip-trigger"` if absent, `data-state="delayed-open"|"instant-open"|"closed"`, and `aria-describedby` while open. Opens on `PointerMove` (after delay unless in skip-delay) or non-pointer `Focus`, and closes on `PointerDown`, `Click`, `Blur`, or `PointerLeave` (when non-hoverable). To show a tooltip on a disabled button (which has `pointer-events-none`), wrap the button in an inline-block `<span>` as the trigger child.

```cpp
template<typename... C> LibraryNode<detail::TooltipContent> TooltipContent(const TooltipContentProps& p, C&&... children);
```

Stateful component (`TooltipContent({...}, children...)`) inside a `Tooltip`. Renders the anchored tooltip `<div>` (`data-slot="tooltip-content"`, `data-state`, `role="tooltip"` unless overridden by `aria_label`) and `overlay::AnchoredArrow` through `overlay::Portal` and `overlay::use_dismissable_layer`, using `use_presence` so exit animations finish before unmounting. Registers document-level `Scroll` (closing when an ancestor scroll container of the trigger scrolls) and `PointerMove` (grace-polygon tracking) listeners only while open and cleans them up on close or unmount.

Example (`type_TooltipProviderProps.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/tooltip.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return TooltipProvider({.delay_duration = 150},
              div("flex justify-center pt-12",
                     Tooltip({},
                          TooltipTrigger({},
                               Button({.variant = ButtonVariant::Outline}, icon("", icons::Save), "Save")),
                          TooltipContent({},
                               el(Tag::P, "", "Save draft (Ctrl+S)")))));
}
```

Mounts a `TooltipProvider` (`delay_duration = 150`) wrapping a `Tooltip` whose `TooltipTrigger` clones an outlined `"Save"` `Button` with `icons::Save` and whose `TooltipContent` renders `"Save draft (Ctrl+S)"` anchored above the button (`SideTop`). Hovering the button opens the portaled tooltip and arrow after the delay.
