# `ui/anim.h`

CSS transitions, keyframe animations, animation inspection and control, and mount-exit presence (`use_presence`, `Presence`).

`ui/anim.h` drives property transitions and keyframe animations directly on the element tree (`ui/dom.h`) without rerunning the style cascade on animation frames. While an element animates, `Element::style` points to an animated copy of its computed style (preserving the cascade's style behind `computed_style(el)`), and elements running identical shareable animations share a single animated style body. When nothing animates, or only offscreen infinite animations remain, no frames are requested. Under `MediaPrefs::reduced_motion`, transitions and finite keyframe animations jump directly to their end states while infinite progress animations (such as spinners or caret blink) continue running. All functions in `ui/anim.h` must be called on the UI thread.

Public signatures share `u32`, `u64`, `f32` (`base/core.h`), `Fn` (`base/fn.h`), `Document`, `Element` (`ui/dom.h`), and `Node`, `Ref`, `Site`, `LibraryComponent` (`ui/tree.h`).

```cpp
struct AnimStats {
  u32 elements = 0;
  u32 bodies = 0;
  u32 transitions = 0;
  u32 animations = 0;
  u32 offscreen = 0;
  u32 started = 0;
  u32 ended = 0;
  u32 written = 0;
  u32 relaid = 0;
  u32 moved = 0;
  u64 bytes = 0;
};
```

Per-frame diagnostics and live memory snapshot returned by `anim_stats(doc)` (and exposed on `FrameStats::anim` after each frame).

- **Live snapshot fields**: `elements` is the number of active elements with an animated style installed; `bodies` is the number of distinct animated style bodies in use (fewer than `elements` when identical animations share a body); `transitions` counts running transitions (including delayed ones) summed per element; `animations` counts active elements with a running or forwards-filling keyframe animation; `offscreen` counts elements running only infinite keyframe animations that did not render visibly in the viewport (never painted, offscreen, `visibility != Visibility::Visible`, or `opacity <= 0` on self or an ancestor, and therefore scheduling zero wakeups); `bytes` is the total heap memory held by the document's animation state, including pooled bodies and bookkeeping tables.
- **Per-frame counters**: `started`, `ended`, `written` (elements whose animated values changed and were marked dirty), `relaid` (subset marked `DirtyLayout` for animated sizes or heights), and `moved` (elements whose animated transform or border radius changed, affecting hit testing) reset to `0` at the beginning of each frame tick.

Example (`type_AnimStats.inc`):

```cpp
#include "ui/anim.h"

using namespace iw;
using namespace iw::ui;

auto example(const AnimStats& value) { return value.elements; }
```

Reads `value.elements` from a `const AnimStats&` snapshot to check how many elements currently have an animated style installed. Compare `value.bodies` against `value.elements` to see how effectively identical animations are sharing style bodies.

```cpp
AnimStats anim_stats(const Document* doc);
```

Returns an `AnimStats` snapshot for `doc` (`doc` must be non-null). Returns a zero-initialized `AnimStats` immediately when no animation state has been allocated on `doc` yet; otherwise walks active animated elements in O(elements) time to sum live counts and heap usage alongside the current frame's counters (`started`, `ended`, `written`, `relaid`, and `moved`).

Example (`anim_stats.inc`):

```cpp
#include "ui/anim.h"

using namespace iw;
using namespace iw::ui;

auto example(const Document* doc) {
  return anim_stats(doc);
}
```

Queries `anim_stats(doc)` on a `const Document*` to inspect active transition counts, shared body counts, offscreen infinite animations, and animation heap usage for performance overlays or tests.

```cpp
void anim_skip_transitions(Document* doc);
```

Suppresses CSS transitions for all style changes through the next frame (`doc->frame + 1`) on `doc` (allocating the document's animation state if needed; `doc` must be non-null). Style changes during that frame snap directly to their new computed values and cancel all running non-follower transitions on elements whose style changed on that frame, while keyframe animations continue unaffected. Call this right before switching theme classes or color modes so every color flips atomically instead of triggering a wash of cross-mode transitions.

Example (`anim_skip_transitions.inc`):

```cpp
#include "ui/anim.h"

using namespace iw;
using namespace iw::ui;

auto example(Document* doc) {
  return anim_skip_transitions(doc);
}
```

Calls `anim_skip_transitions(doc)` on `Document* doc` so style changes resolved on the next frame (such as toggling light and dark mode) snap immediately without running color transitions.

```cpp
void anim_finish(Document* doc, Element* el);
```

Immediately finishes all transitions and any finite keyframe animation currently running on `el` in `doc` (both must be non-null; no-op if `doc` has no animation state or `el` is not animating). Detaches `el` into its own body if shared, clears all active transitions (restoring their computed end values), and advances any finite keyframe animation (`iterations != 0`) to its end state (preserving `fill: forwards` when configured). Infinite keyframe animations (`iterations == 0`) continue running. Marks `el` dirty for paint and layout as needed; queues any registered `anim_on_idle` listener for delivery on the next frame tick whenever `!anim_running(el)`, and uninstalls the animated style only when no infinite or finished `fill: forwards` keyframe animation remains either.

Example (`anim_finish.inc`):

```cpp
#include "ui/anim.h"

using namespace iw;
using namespace iw::ui;

auto example(Document* doc, Element* el) {
  return anim_finish(doc, el);
}
```

Calls `anim_finish(doc, el)` to jump `el`'s running transitions and finite keyframe animation to their end states immediately. Useful inside a layout effect to skip the opening animation on content that starts mounted open.

```cpp
bool anim_running(const Element* el);
```

Returns `true` if `el` (must be non-null) currently has at least one active transition (including during its delay) or an unfinished finite keyframe animation (`iterations != 0`). Returns `false` when `el` is not animating, runs only an infinite keyframe animation, or holds a completed keyframe animation filling forwards. This matches the exact condition awaited by `anim_on_idle` and `use_presence`. Runs in O(1) time.

Example (`anim_running.inc`):

```cpp
#include "ui/anim.h"

using namespace iw;
using namespace iw::ui;

auto example(const Element* el) {
  return anim_running(el);
}
```

Checks `anim_running(el)` on a `const Element*` to test whether any finite transition or keyframe animation is still in progress on `el`. Infinite spinners and forwards-filling finished animations return `false`.

```cpp
bool anim_on_idle(Document* doc, Element* el, Fn<void()> fn);
```

Registers `fn` to run once on the frame tick that sees `anim_running(el)` become `false` (or the next tick when a style change or `anim_finish` ended them outside a tick), returning `true` if registered (`doc` and `el` must be non-null).

- **Replacement and cancellation**: calling `anim_on_idle` unconditionally cancels any previously registered or already-queued listener for `el`, even if `fn` is null or nothing is currently running. Passing a null `fn` simply unregisters any pending listener and returns `false`.
- **No-op when idle**: returns `false` without storing or invoking `fn` if `doc` has no animation state or `!anim_running(el)`. Destroying `el` cancels any pending or queued listener without invoking it.

Example (`anim_on_idle.inc`):

```cpp
#include "ui/anim.h"

using namespace iw;
using namespace iw::ui;

auto example(Document* doc, Element* el, Fn<void()> fn) {
  return anim_on_idle(doc, el, fn);
}
```

Registers a one-shot completion callback `fn` for `el` via `anim_on_idle(doc, el, fn)`. Check the boolean return value: `false` means no finite animation is currently running on `el` and `fn` will not be called.

```cpp
f32 anim_content_height(const Element* el);
```

Computes the intrinsic border-box height `el` (must be non-null) would occupy under `height: auto`, derived from its in-flow children's laid-out rectangles (`0.0f` if `computed_style(el)` is null before first style resolution). Ignores `Display::None`, `Position::Absolute`, and `Position::Fixed` children, descends recursively through `Display::Contents` wrappers, includes `el`'s top and bottom borders and resolved paddings, and counts positive fixed child bottom margins only when `el` establishes margin containment (non-visible `overflow_y`, flex/grid/inline-block display, positive bottom padding, or positive bottom border). Used by accordion and collapsible height animations regardless of any height currently forced by an animation.

Example (`anim_content_height.inc`):

```cpp
#include "ui/anim.h"

using namespace iw;
using namespace iw::ui;

auto example(const Element* el) {
  return anim_content_height(el);
}
```

Queries `anim_content_height(el)` on a `const Element*` to measure the full `height: auto` border-box target height of an expandable container from its last laid-out children, ignoring any height currently imposed by an active transition or keyframe animation.

```cpp
struct PresenceState {
  bool mounted = false;
  bool open = false;
  bool initial = false;
  Ref<Element*> ref;
};
```

Hook result returned by `use_presence` controlling conditional rendering and exit-animation state.

- `mounted` (`false` by default): `true` while `present` is `true` or an exit animation is still running; skip rendering the content when `false`.
- `open` (`false` by default): equals `present` (`true` when open, `false` while exiting), intended to drive `data-state="open"` versus `"closed"`.
- `initial` (`false` by default): `true` on the initial render when mounted open, then cleared by the first layout effect (useful for skipping entrance animations on already-open panels).
- `ref`: `Ref<Element*>` that must be attached to the animated root element (`->ref(pr.ref)`) so `use_presence` can observe its finite transitions and exit animations.

Example (`type_PresenceState.inc`):

```cpp
#include "ui/anim.h"

using namespace iw;
using namespace iw::ui;

auto example(const PresenceState& value) { return value.mounted; }
```

Reads `value.mounted` from a `const PresenceState&` to decide whether to render the animated panel node or return `nullptr` once its exit animation finishes. While `mounted` stays `true` after `open` turns `false`, the panel remains in the tree long enough to animate out.

```cpp
PresenceState use_presence(bool present, Fn<void()> on_exit_complete = nullptr, Site site = Site());
```

Component hook that keeps exiting content mounted after `present` transitions to `false` until its finite exit transitions or keyframe animations finish, then invokes `on_exit_complete` immediately before the same-frame rerender that unmounts the exiting subtree (before paint).

- **Exit detection**: in a layout effect after `present` becomes `false`, attaches `anim_on_idle` to `ref.get()`. If a finite transition or exit animation started during style resolution, the content stays mounted with `open == false` until idle; if `ref.get()` is null or has no running finite animation (including under reduced motion), it runs `on_exit_complete` immediately before the same-frame unmount rerender before paint.
- **Reopening and callbacks**: flipping `present` back to `true` mid-exit cancels the pending `anim_on_idle` listener and keeps the element mounted (`open == true`). Each render updates the stored `on_exit_complete` callback so exit completion always invokes the latest closure, and generation tracking ensures stale callbacks cannot unmount a reopened element.

Example (`use_presence.inc`):

```cpp
#include "ui/anim.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return use_presence(true);
}
```

Calls `use_presence(true)` inside a component render function to obtain a `PresenceState` whose `mounted`, `open`, `initial`, and `ref` fields drive open/closed `data-state` attributes and exit-aware unmounting.

```cpp
struct PresenceProps {
  bool present = false;
  Fn<void()> on_exit_complete;
};
```

Configuration struct passed to `Presence` alongside a single child element node (such as one built with `div`). `present` (`false` by default) controls whether the child should be open (`true`) or exiting/unmounted (`false`), and `on_exit_complete` (optional `Fn<void()>`) runs when the exit animation finishes, immediately before the same-frame rerender that unmounts the child.

```cpp
template<typename... C> LibraryNode<detail::Presence> Presence(const PresenceProps& p, C&&... children);
```

Direct-call component (`Presence(props, child)`) wrapping `use_presence(p.present, p.on_exit_complete)` around a single child element node using an as-child clone pattern (no wrapper box). Returns `nullptr` when unmounted or when given no children. Only the first child is rendered, and it must be an element node (`NodeKind::Element`, asserted in debug builds); `Presence` clones it with `data-state="open"` (when `open` is `true`) or `"closed"` (while exiting) and binds the presence `Ref<Element*>` so its exit transitions and finite animations are awaited automatically.

Example (`type_PresenceProps.inc`):

```cpp
#include "ui/anim.h"

using namespace iw;
using namespace iw::ui;

Node* example() {
  return Presence(PresenceProps{.present = true},
      div("rounded-md border border-border bg-card px-4 py-3 text-sm text-card-foreground shadow-xs "
             "transition-opacity duration-150 data-[state=closed]:opacity-0",
             div("font-medium", "Presence panel"),
             div("mt-1 text-muted-foreground",
                    "Stays mounted while data-state=\"closed\" finishes its exit transition.")));
}
```

Renders a bordered card wrapped in `Presence(PresenceProps{.present = true}, div(...))`. `Presence` clones the child element node with `data-state="open"` and attaches its internal presence ref directly without introducing an extra wrapper element. When `present` later becomes `false`, `data-state` flips to `"closed"`, starting the `transition-opacity duration-150` fade and keeping the card mounted until the transition finishes.
