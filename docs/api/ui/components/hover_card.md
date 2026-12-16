# `ui/components/hover_card.h`

A floating preview card anchored to a link or button, built on the overlay
primitives in `ui/overlay.h`. Call `HoverCard`, `HoverCardTrigger`, and
`HoverCardContent` directly with their props and children:
hovering or focusing the trigger opens the card after `open_delay`, and
leaving it closes the card after `close_delay`. Moving the pointer from the
trigger into the card cancels the pending close timer so the user can read or
click links inside the preview.

Because the card renders through `overlay::Portal` into the top layer without
a focus trap or focus guards, tabbable elements inside `HoverCardContent`
remain in the document tab order after the rest of the page rather than
immediately after the trigger. Use `HoverCard` for supplementary previews of
what a link points to; use a popover or dialog when the user needs to invoke
actions directly from a control.

```cpp
struct HoverCardProps {
  overlay::Controlled<bool> open;
  bool default_open = false;
  Fn<void(bool open)> on_open_change;
  f64 open_delay = 700;
  f64 close_delay = 300;
};
```

Options for `HoverCard`:

- `open` (`overlay::Controlled<bool>`, default unset): assign `true` or
  `false` to control open state from parent state; leave unset for
  uncontrolled state.
- `default_open` (`bool`, default `false`): initial open state at mount when
  `open` is unset.
- `on_open_change` (`Fn<void(bool open)>`): called when the open state changes
  (or requests a change when controlled).
- `open_delay` (`f64`, default `700`): milliseconds between entering or
  focusing the trigger and opening the card.
- `close_delay` (`f64`, default `300`): milliseconds between leaving the
  trigger or card (or blurring the trigger) and closing the card. Entering
  either the trigger or the card cancels any pending close timer.

```cpp
struct HoverCardTriggerProps {
  Str classes;
};
```

Options for `HoverCardTrigger`:

- `classes` (`Str`, default empty): utility classes applied to the fallback
  `<a>` element created with `el(Tag::A, ...)` when `HoverCardTrigger` has
  plain text or multiple children. Ignored when `HoverCardTrigger` wraps a
  single element child, which keeps its own classes.

```cpp
struct HoverCardContentProps {
  Str classes;
  Side side = SideBottom;
  overlay::AnchoredAlign align = overlay::AnchoredAlign::Center;
  f32 side_offset = 4;
  f32 align_offset = 0;
  bool avoid_collisions = true;
  overlay::Insets collision_padding;
  bool sticky_always = false;
  bool hide_when_detached = false;
  Fn<void(Event&)> on_escape_key_down;
  Fn<void(Event&)> on_pointer_down_outside;
  Fn<void(Event&)> on_focus_outside;
  Fn<void(Event&)> on_interact_outside;
};
```

Options for `HoverCardContent`:

- `classes` (`Str`, default empty): classes merged after `kHoverCardContent`
  (256 px wide `w-64`, `rounded-md` 7 px corners, 16 px padding, popover
  surface, shadow, and enter/exit animations).
- `side` (`Side`, default `SideBottom`): preferred side of the trigger
  (`SideTop`, `SideRight`, `SideBottom`, or `SideLeft` from `ui/style.h`).
- `align` (`overlay::AnchoredAlign`, default `Center`): alignment along the
  chosen side (`Start`, `Center`, or `End`).
- `side_offset` (`f32`, default `4`): distance in pixels between the trigger
  and the card.
- `align_offset` (`f32`, default `0`): pixel shift along the side away from
  the aligned edge for `Start` and `End` alignment.
- `avoid_collisions` (`bool`, default `true`): shifts or flips the card to
  stay inside the viewport boundary.
- `collision_padding` (`overlay::Insets`, default all `0`): inset margin in
  pixels from viewport edges for collision checks.
- `sticky_always` (`bool`, default `false`): keeps shifting the card into view
  even past the trigger's bounds.
- `hide_when_detached` (`bool`, default `false`): hides the card and sets
  `data-detached` when the trigger is scrolled or clipped out of view.
- `on_escape_key_down`, `on_pointer_down_outside`, `on_focus_outside`,
  `on_interact_outside` (`Fn<void(Event&)>`): dismissal hooks from
  `overlay::use_dismissable_layer`. Calling `e.prevent_default()` in
  `on_escape_key_down`, `on_pointer_down_outside`, or `on_interact_outside`
  keeps the card open. `HoverCardContent` always prevents default after
  invoking `on_focus_outside`, so moving focus outside the card never
  dismisses it directly (blurring the trigger still schedules `close_delay`).

```cpp
template<typename... C> LibraryNode<detail::HoverCard> HoverCard(const HoverCardProps& p, C&&... children);
```

Root component that owns the open state (controlled or uncontrolled via
`overlay::use_controllable_state`), the open/close timers, and the anchor ref,
providing them to `HoverCardTrigger` and `HoverCardContent` through context.
Unmounting `HoverCard` clears any pending open or close timer so stale
callbacks never fire after removal.

```cpp
template<typename... C> LibraryNode<detail::HoverCardTrigger> HoverCardTrigger(const HoverCardTriggerProps& p, C&&... children);
```

Attaches hover (`PointerEnter`/`PointerLeave`) and focus (`Focus`/`Blur`)
handlers, `data-state="open"|"closed"`, and the anchor ref to the trigger
element. When passed a single non-text element child (such as a `Button` or an
`el(Tag::A, ...)` with an `href`), it clones that child and preserves its
classes and any existing `data-slot`; otherwise it wraps its children in a
fallback `Tag::A` element with `p.classes` and `data-slot="hover-card-trigger"`
(note that an `<a>` without `href` responds to pointer hover but is not
keyboard-focusable unless given `href` or `tab_index`).

```cpp
template<typename... C> LibraryNode<detail::HoverCardContent> HoverCardContent(const HoverCardContentProps& p, C&&... children);
```

Renders the floating card (`data-slot="hover-card-content"`, `data-state`,
`data-side`, `data-align`) through `overlay::Portal` and
`overlay::AnchoredContent` (publishing `--ui-hover-card-*` sizing and
transform-origin variables). Uses `use_presence` so exit animations complete
before unmounting; returns `nullptr` while closed and unmounted. Pressing the
pointer inside the card suppresses pointer-leave closing until the button is
released anywhere in the document; Escape or a pointer press outside the card
closes it immediately, clearing pending timers and bypassing `close_delay`.

Example (`type_HoverCardProps.inc`):

```cpp
#include "ui/components/avatar.h"
#include "ui/components/button.h"
#include "ui/components/hover_card.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div(
      "flex justify-center pt-1",
      HoverCard({.open_delay = 200, .close_delay = 150},
           HoverCardTrigger({},
                Button({.variant = ButtonVariant::Link}, "@inkwell")),
           HoverCardContent({.classes = "flex w-72 gap-3"},
                Avatar({}, AvatarFallback({}, "IW")),
                div("flex flex-col gap-1",
                       el(Tag::H4, "text-sm font-semibold", "@inkwell"),
                       el(Tag::P, "text-sm text-muted-foreground",
                             "Native desktop UI toolkit and rich text editor."),
                       div("text-xs text-muted-foreground", "Joined December 2021")))));
}
```

Calls `HoverCard` with a `ButtonVariant::Link` trigger inside
`HoverCardTrigger` and a 288 px (`w-72`) `HoverCardContent` holding an
`Avatar` (`AvatarFallback` initials `"IW"`) and text built with `div` and
`el`. Hovering the trigger fires the 200 ms `open_delay` timer and opens the
portalled preview card anchored below `@inkwell`.
