# `ui/events.h`

DOM event dispatch (`dispatch`, `dispatch_bubbling`, `key_default`, `event_bubbles`), document listeners, focus and inertness (`is_focusable`, `is_tabbable`, `is_inert`, `focus`, `blur`, `focus_next`, `focus_into_view`), scrolling and snap stops (`scroll_to`, `scroll_snap`, `scroll_into_view`, `scroll_rect_into_view`), pointer capture and press lifecycle, and form activation (`click`, `submit`, `form_of`, `default_button`, `wheel_delta`).

`ui/events.h` converts platform input into UI events (`ui/dom.h`), routes them through capture and bubble passes across the element tree, maintains pseudo-class interaction states (`StateHover`, `StateActive`, `StateFocus`, `StateFocusVisible`, `StateFocusWithin`), enforces modal and `inert` boundaries, and drives wheel, keyboard, scrollbar, smooth, and touch-pan scrolling with optional snap stops. All functions in `ui/events.h` must be called on the UI thread.

Public signatures share `u8`, `u32`, `f32` (`base/core.h`), `Slice` (`base/array.h`), `V2`, `Rect` (`base/math.h`), `Fn` (`base/fn.h`), `Document`, `Element`, `Event`, `EventType`, `ScrollAlign` (`ui/dom.h`), and `platform::Event`, `platform::MouseButton` (`platform/platform.h`).

```cpp
bool dispatch(Document* doc, Event& e);
```

Dispatches `e` through the element tree using DOM capture and bubble passes, returning `true` if any handler or document listener ran.

- **Delivery order**: capture document listeners on `doc` (when non-null, with `e.current == nullptr`) -> element capture handlers from root down to `e.target` -> `e.target` non-capture handlers -> for bubbling types (`event_bubbles(e.type)`), ancestor non-capture handlers up to root -> bubbling document listeners on `doc` (`e.current == nullptr`).
- **Path and listener snapshotting**: the element path and matching document listeners are captured before the first callback runs, so callbacks may safely add/remove listeners or mutate the tree; destroying `e.target` or `doc` stops remaining delivery.
- **Null handling and propagation**: `doc` may be null (skipping document listeners); with non-null `doc`, `e.target` may be null so only document listeners receive `e`. `e.stop_propagation()` lets remaining matching handlers on the current element (or current document-listener pass) finish, then halts further passes.
- **Manual pointer presses**: dispatching a primary-button `PointerDown` starts a manual press step (superseding any running press without activating `press_active`, leaving `Event::press` at `0`); primary-button `PointerUp` and `PointerCancel` end it.

Example (`dispatch.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(Document* doc, Event& e) {
  return dispatch(doc, e);
}
```

Calls `dispatch(doc, e)` to route an `Event` through capture document listeners, element capture handlers, target/bubbling handlers, and bubbling document listeners, returning whether any listener ran. Check `e.prevented` afterwards to decide whether to run a default action.

```cpp
bool dispatch_bubbling(Document* doc, Event& e);
```

Dispatches `e` without its capture pass: runs `e.target`'s non-capture handlers, then for bubbling event types runs ancestor non-capture handlers up to root followed by `doc`'s bubbling document listeners, returning whether any handler ran. Intended for replaying an event that a capture handler previously held back with `stop_propagation()` and `prevent_default()` so each listener observes it once. `e` should start unstopped and unprevented (`stopped == false`, `prevented == false`). Pointer events reach their existing press without beginning or ending a press again.

```cpp
void key_default(Document* doc, const Event& e);
```

Runs the built-in keyboard default action for `e` on `doc` (no-op if `doc` is null or `e.type` is neither `KeyDown` nor `KeyUp`).

- **`KeyDown` (when `!e.prevented`)**: `Tab` and `Shift+Tab` move sequential focus (`focus_next`), `Menu` and `Shift+F10` dispatch `ContextMenu` on the focused element, `Enter` clicks a focused button, `Space` presses a focused button, and arrow/PageUp/PageDown/Home/End keys scroll a focused scroll container.
- **`KeyUp`**: releasing a `Space` key that pressed a button ends the active press and clicks the button unless `e.prevented` or focus has left the button.

Example (`dispatch_bubbling.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

// A key a capture handler held back (stopped and prevented), and its release, held while the key
// waited: the bubbling handlers and listeners hear both later, then each does what it would have
// done live (Tab moves the focus; Space presses a focused button, and its release clicks it).
void example(Document* doc, Element* target, platform::Key key, u8 mods) {
  Event down{.type = EventType::KeyDown, .target = target, .key = key, .mods = mods};
  dispatch_bubbling(doc, down);
  key_default(doc, down);
  Event up{.type = EventType::KeyUp, .target = target, .key = key, .mods = mods};
  dispatch_bubbling(doc, up);
  key_default(doc, up);
}
```

Replays a held `KeyDown` and its matching `KeyUp` via `dispatch_bubbling` followed by `key_default`. Holding `KeyUp` alongside `KeyDown` preserves the full keyboard interaction sequence: `Tab` moves focus unless prevented, and `Space` presses a focused button on down and clicks it on release.

```cpp
bool event_bubbles(EventType t);
```

Returns `true` if `EventType` `t` propagates from `target` up through ancestor elements and bubbling document listeners, or `false` for non-bubbling types. The six non-bubbling event types are `PointerEnter`, `PointerLeave`, `Focus`, `Blur`, `Scroll`, and `SetRange`; all other `EventType` values bubble. Runs in O(1) time.

Example (`event_bubbles.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return event_bubbles(EventType::PointerDown);
}
```

Queries `event_bubbles(EventType::PointerDown)` to test whether a given `EventType` participates in bubbling. Returns `true` for `PointerDown`, `Click`, `KeyDown`, `Input`, `Change`, and `Submit`, and `false` for `PointerEnter`, `PointerLeave`, `Focus`, `Blur`, `Scroll`, and `SetRange`.

```cpp
u32 add_document_listener(Document* doc, EventType type, Fn<void(Event&)> fn, bool capture = false);
```

Registers a document-level listener `fn` on `doc` (`doc` must be non-null) for `type`, returning a non-zero `u32` handle for `remove_document_listener`. Capture listeners (`capture = true`) run first in registration order before any element's capture handlers; bubbling listeners (`capture = false`) run last after the root's bubbling handlers for bubbling event types only. Listeners observe `e.current == nullptr` and also hear events with a null `e.target` (such as presses outside any element or over modal-inert areas). Stopping propagation inside a document listener skips subsequent passes without stopping remaining listeners in the same document pass.

Example (`add_document_listener.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(Document* doc, Fn<void(Event&)> fn) {
  return add_document_listener(doc, EventType::PointerDown, fn);
}
```

Registers a bubbling document-level `PointerDown` listener on `doc` with `add_document_listener` and returns its non-zero listener ID. Store the returned ID and pass it to `remove_document_listener` on cleanup (for example inside `use_effect` cleanup).

```cpp
void remove_document_listener(Document* doc, u32 id);
```

Unregisters the document listener previously added on `doc` (`doc` must be non-null) with ID `id`, preserving the registration order of remaining listeners. Safe no-op if `id == 0`, `doc` has no event state, or `id` is not registered. Safe to call from inside a running document listener because each dispatch snapshots its listener list beforehand.

Example (`remove_document_listener.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(Document* doc) {
  return remove_document_listener(doc, 1);
}
```

Calls `remove_document_listener(doc, 1)` to detach a document listener by the non-zero ID returned from `add_document_listener`. Calling it with an already-removed ID or `0` is a safe no-op.

```cpp
bool is_focusable(const Element* el);
```

Returns `true` if `el` (`el` must be non-null) can receive focus: it has a resolved `style` with `Visibility::Visible`, is not marked `StateDisabled`, is natively focusable (`Button`, `Input`, `TextArea`, or `A` with an `href` attribute) or sets `el->focusable` or `el->tab_index >= 0`, and neither `el` nor any ancestor lacks a style, has `Display::None`, or has `StateInert`. Does not check modal inertness (`is_inert`). Runs in O(depth) time.

Example (`is_focusable.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(const Element* el) {
  return is_focusable(el);
}
```

Tests `is_focusable(el)` on a `const Element*` before programmatically moving focus or deciding whether a control can accept focus. Checks style resolution, visibility, disabled state, display ancestry, and `StateInert`.

```cpp
bool is_tabbable(const Element* el);
```

Returns `true` if `el` (`el` must be non-null) participates in sequential `Tab` / `Shift+Tab` keyboard navigation: `is_focusable(el)` is `true` and either `el->tab_index >= 0` or `el->tab_index == -1` on a natively focusable tag (`Button`, `Input`, `TextArea`, or `A` with `href`). Elements with `tab_index < -1` (programmatic focus only) return `false`. Runs in O(depth) time.

Example (`is_tabbable.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(const Element* el) {
  return is_tabbable(el);
}
```

Tests `is_tabbable(el)` on a `const Element*` to check whether sequential `Tab` navigation will stop on `el`. Elements with `tab_index < -1` can still be focused programmatically while returning `false` here.

```cpp
bool is_inert(const Document* doc, const Element* el);
```

Returns `true` if `el` is non-interactive in `doc` (`doc` must be non-null; returns `false` if `el` is null): either `el` or an ancestor carries `StateInert`, or a modal layer is active on `doc` and `el` is neither the modal boundary, inside it, nor in a subtree painting above it in CSS stacking/tree order under their lowest common ancestor. Inert elements ignore pointer hits, cannot take focus, and ignore wheel scrolling. Runs in O(depth) time.

Example (`is_inert.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(const Document* doc, const Element* el) {
  return is_inert(doc, el);
}
```

Checks `is_inert(doc, el)` to determine whether `el` is blocked by an `inert` ancestor or by an active modal dialog layer painting above it before routing custom interactions or focus.

```cpp
void focus(Document* doc, Element* el, bool visible);
```

Moves keyboard focus in `doc` (`doc` must be non-null) to `el`, or blurs focus when `el` is null.

- **Guards**: non-null `el` is ignored if `!is_focusable(el)` or `is_inert(doc, el)` under a modal layer. Text controls (`TextArea` and non-file `Input`) always force `visible = true`.
- **Same target**: if `el` already has focus, updates `StateFocusVisible` (when the window is focused) without dispatching events.
- **Event sequence**: dispatches `Blur` then `FocusOut` on the previous focused element (`related = el`), then (unless handlers redirected focus, closed `doc`, or destroyed `el`) sets `doc->focus = el`, updates `StateFocus`/`StateFocusVisible`/`StateFocusWithin`, and dispatches `Focus` then `FocusIn` on `el` (`related = previous`).

Example (`focus.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(Document* doc, Element* el) {
  return focus(doc, el, true);
}
```

Calls `focus(doc, el, true)` to move focus to `el` with `StateFocusVisible` enabled, matching keyboard-driven navigation. Pass `last_input_keyboard(doc)` for `visible` when focus moves from a handler that may run on either pointer or keyboard input.

```cpp
bool last_input_keyboard(const Document* doc);
```

Returns `true` if the most recent input event processed on `doc` (`doc` must be non-null) was a keyboard press rather than a pointer press, or `false` before any event state exists. Components pass this value as the `visible` flag to `focus()` so keyboard navigation shows focus rings while mouse clicks do not. Runs in O(1) time.

Example (`last_input_keyboard.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(const Document* doc) {
  return last_input_keyboard(doc);
}
```

Queries `last_input_keyboard(doc)` to decide whether a programmatic focus move should display `StateFocusVisible`. Returns `true` when the latest input on `doc` was a key press and `false` after pointer input or before any input arrives.

```cpp
void blur(Document* doc, Element* el = nullptr);
```

Clears focus on `doc` (`doc` must be non-null) by calling `focus(doc, nullptr, false)` when `doc->focus` is non-null and either `el` is null (blur whatever currently has focus) or `el == doc->focus`. Does nothing if nothing is focused or a different element holds focus.

Example (`blur.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(Document* doc) {
  return blur(doc);
}
```

Calls `blur(doc)` with the default null `el` to remove focus from whichever element is currently focused in `doc`, dispatching `Blur` and `FocusOut` on that element and clearing `StateFocus` / `StateFocusWithin` up its ancestor chain.

```cpp
Element* focus_next(Document* doc, bool backward);
```

Moves focus sequentially to the next (`backward = false`) or previous (`backward = true`) tabbable element in `doc` (`doc` must be non-null; returns `nullptr` if `doc->root` is null), wrapping around at the ends.

- **Ordering**: ascending positive `tab_index` values first, then `tab_index == 0` and natively tabbable elements (`tab_index == -1`) in tree order. Under an active modal layer, only elements from the modal layer onward in tree order participate.
- **Fallback start**: when starting from a non-tabbable focused element or no focus (remembering where focus last was), selects the next or previous tabbable candidate in tree order.
- **Reveal and return**: focuses and scrolls the candidate into view via `focus_into_view`; returns the newly focused `Element*`, or `nullptr` if nothing is tabbable or if focus/scroll handlers moved focus away, destroyed the element, or closed `doc`.

Example (`focus_next.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(Document* doc) {
  return focus_next(doc, true);
}
```

Calls `focus_next(doc, true)` to move focus backward (`Shift+Tab` order) to the previous tabbable element in `doc` and scroll it into view, returning the newly focused element or `nullptr`.

```cpp
enum class ScrollBehavior : u8 {
  Instant, Smooth
};
```

Animation mode (`enum class ScrollBehavior : u8`) for `scroll_to`:

- `Instant`: jumps immediately to the clamped target offset, cancelling any active smooth scroll or fling on the container.
- `Smooth`: eases to the target offset over `200 ms` on the owning `Runtime`'s frames (falls back to an instant jump under `MediaPrefs::reduced_motion` or when no `Runtime` owns the document; any user scroll or instant scroll interrupts it where it stands).

```cpp
struct ScrollOptions {
  ScrollBehavior behavior = ScrollBehavior::Instant;
  bool snap = false;
};
```

Options struct passed to `scroll_to`:

- `behavior` (`ScrollBehavior::Instant` by default): `Instant` or `Smooth`.
- `snap` (`false` by default): when `true` and the element is a scroll container with snap stops registered via `scroll_snap`, snaps the requested `offset` to the nearest configured stop along each snapped axis before scrolling.

```cpp
bool scroll_to(Element* el, V2 offset, const ScrollOptions& options = {});
```

Scrolls scroll container `el` (`el` must be non-null, UI thread) to logical-pixel `offset` (clamped to `[0, scroll_max]`), using `options` (`Instant` without snapping by default). Dispatches a non-bubbling `Scroll` event in `el`'s document (document listeners run too). Interrupts any active smooth scroll or fling on instant scrolls, and returns `true` if the scroll offset changed (or for `Smooth`, if a smooth scroll will move), or `false` if already at the clamped target.

Example (`scroll_to.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

// A carousel's Next button: eases to the slide after the one it shows (scroll_snap stops).
auto example(Element* carousel) {
  return scroll_to(carousel, {carousel->scroll().x + 300, 0}, {.behavior = ScrollBehavior::Smooth, .snap = true});
}
```

Advances a horizontal `carousel` scroll container by `300 px` using `scroll_to` with `ScrollBehavior::Smooth` and `.snap = true`. Because snapping is requested, the target resolves to the nearest registered `scroll_snap` stop and eases there over `200 ms`.

```cpp
struct ScrollSnap {
  Slice<const f32> x;
  Slice<const f32> y;
};
```

Axis-aligned snap stop arrays `{Slice<const f32> x, Slice<const f32> y}` passed to `scroll_snap`. Each value is a physical scroll offset in logical pixels (`x == 0` is the left edge even in RTL content). Stops may appear in any order, may include duplicates, and are clamped to `[0, scroll_max]` when used; leaving a slice empty lets that axis scroll freely.

```cpp
void scroll_snap(Document* doc, Element* el, const ScrollSnap& snap);
```

Replaces the snap stops stored on `el` in `doc` (both must be non-null, checked with `IW_CHECK`; UI thread) with a copy of all finite values from `snap`. Passing empty slices for both axes clears stops and frees map storage when empty.

- **User scrolling**: wheel notches, arrow/PageUp/PageDown/Home/End keys, and scrollbar track clicks advance to the next stop in their direction; touchpads, thumb drags, and touch pans settle smoothly on the nearest stop (touchpads `120 ms` after the last delta or when input moves to another container); flings glide to a stop along their travel direction.
- **Misuse diagnostics**: non-finite stops are dropped; stops registered on a non-scroll-container are kept and apply once it becomes scrollable (each misuse logs once in debug builds). Stops are removed automatically when `el` is destroyed.

Example (`scroll_snap.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

// A carousel of four 300 px pages that wheel, keys, drags, pans and flings come to rest on.
auto example(Document* doc, Element* carousel) {
  static const f32 pages[] = {0, 300, 600, 900};
  scroll_snap(doc, carousel, {.x = {pages, IW_COUNT(pages)}});
}
```

Registers four horizontal snap stops (`0`, `300`, `600`, `900` logical px) on `carousel` via `scroll_snap`, copying the stack/static slice into document state so wheel notches, keys, drags, pans, and flings come to rest on page boundaries.

```cpp
bool scroll_into_view(Element* el);
```

Walks scroll containers along `el`'s containing-block chain (`el` must be non-null, UI thread) and scrolls each by the minimum amount (`Nearest` on both axes, aligning the leading edge if `el`'s border box is larger than the scrollport) to reveal `el` using current layout. Interrupts active smooth scroll or fling on visited containers, halts safely if a `Scroll` handler destroys `el`, a container, or the document, and returns `true` if any container scrolled.

Example (`scroll_into_view.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(Element* el) {
  return scroll_into_view(el);
}
```

Calls `scroll_into_view(el)` to bring `el`'s border box into view across every enclosing scroll container using minimal scrolling, returning `true` when at least one container changed offset.

```cpp
void set_pointer_capture(Document* doc, Element* el, u32 pointer = kPrimaryPointer);
```

Redirects pointer moves and releases for `pointer` (defaults to `kPrimaryPointer`, the primary mouse or first active contact; otherwise pass `Event::pointer.id`) in `doc` (`doc` must be non-null) to `el` (or releases capture when `el` is null). Replacing or releasing capture while a button or press is active dispatches `PointerCancel` to the previous capture target. Passing an explicit `pointer != kPrimaryPointer` that is not currently down is ignored (and logs once in debug builds when `el` is non-null).

Example (`set_pointer_capture.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(Document* doc, Element* el) {
  return set_pointer_capture(doc, el);
}
```

Calls `set_pointer_capture(doc, el)` with the default `kPrimaryPointer` so primary-pointer moves and release route to `el` even if the pointer leaves `el`'s bounds during a drag.

```cpp
void release_pointer_capture(Document* doc, u32 pointer = kPrimaryPointer);
```

Releases pointer capture for `pointer` (default `kPrimaryPointer`) on `doc` (`doc` must be non-null). Equivalent to `set_pointer_capture(doc, nullptr, pointer)` when `doc` has event state (sending `PointerCancel` to the captured element if its press is still active), and a safe no-op otherwise or when `pointer` is not currently down.

Example (`release_pointer_capture.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(Document* doc) {
  return release_pointer_capture(doc);
}
```

Calls `release_pointer_capture(doc)` to drop primary-pointer capture on `doc` when a drag or custom interaction finishes early, sending `PointerCancel` to the former capture target if the press is still active.

```cpp
void consume_press(Document* doc);
```

Prevents the active primary press on `doc` (`doc` must be non-null) from synthesizing `Click` or `DoubleClick` on release, regardless of where the release lands. Call it during the press's `PointerDown`, `PointerMove`, or `PointerUp` handlers once a drag or gesture claims the press. Calling it from a secondary touch/pen contact's handler leaves the primary press untouched; calling it outside a press or inside `Click` itself is ignored and logs once in debug builds.

Example (`consume_press.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(Document* doc) {
  return consume_press(doc);
}
```

Calls `consume_press(doc)` during a pointer drag so releasing the button finishes the drag cleanly without also firing a stray `Click` or `DoubleClick` event on the element underneath.

```cpp
Element* pointer_press(Document* doc, platform::MouseButton* button = nullptr);
```

Returns the `Element*` where the ongoing primary press on `doc` (`doc` must be non-null) started, or `nullptr` if no primary press is active. Remains populated during that press's `PointerUp` so release handlers can confirm the release belongs to the same press (for example drag-selecting a menu item from its trigger). When `button` is non-null, writes the press's `platform::MouseButton` (or `MouseButton::None` when returning `nullptr`).

Example (`pointer_press.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(Document* doc) {
  return pointer_press(doc);
}
```

Calls `pointer_press(doc)` to inspect which element initiated the current primary press (returning `nullptr` when idle). Pass a `platform::MouseButton*` second argument to also read which button started the press.

```cpp
bool click(Document* doc, Element* el, u8 mods = 0);
```

Programmatically activates `el` on `doc` (`doc` must be non-null) like a keyboard click, returning `true` if any handler ran. Returns `false` immediately if `el` is null or inside a disabled subtree (`StateDisabled`). Dispatches a bubbling `EventType::Click` with `button = MouseButton::Left`, `clicks = 0`, and modifier flags `mods`, then runs the click default action (submitting the enclosing `Form` if `el` is a submit button) unless a handler called `prevent_default()`.

Example (`click.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(Document* doc, Element* el) {
  return click(doc, el);
}
```

Calls `click(doc, el)` to dispatch a synthetic left-button click with `clicks = 0` on `el` and execute its default action (such as submitting an enclosing form) unless prevented by a handler.

```cpp
void submit(Document* doc, Element* form, Element* submitter);
```

Dispatches a bubbling `EventType::Submit` event targeting `form` in `doc` (`doc` may be null if no document listeners are needed) with `Event::related = submitter` (which may be `nullptr` for implicit submission without a button). Safe no-op when `form` is null.

Example (`submit.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(Document* doc, Element* form, Element* submitter) {
  return submit(doc, form, submitter);
}
```

Calls `submit(doc, form, submitter)` to dispatch a bubbling `Submit` event on `form` identifying `submitter` via `Event::related`. Pass `nullptr` for `submitter` when submitting programmatically without a specific button.

```cpp
Element* form_of(Element* el);
```

Walks strict ancestors starting from `el->parent` upward (`el` may be null) and returns the nearest ancestor `Element*` whose `tag == Tag::Form`, or `nullptr` if none exists. Does not return `el` itself even when `el->tag == Tag::Form`. Runs in O(depth) time.

Example (`form_of.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(Element* el) {
  return form_of(el);
}
```

Calls `form_of(el)` to locate the enclosing `Tag::Form` ancestor of a button, input, or custom form control so handlers can dispatch `submit` or locate the form's `default_button`.

```cpp
Element* default_button(Element* form);
```

Walks descendants of `form` (`form` may be null) in pre-order tree order and returns the first submit button (`Tag::Button` whose `type` attribute is absent or equals `"submit"`), or `nullptr` if none exists. Used for implicit form submission when pressing Enter inside a form input.

Example (`default_button.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(Element* form) {
  return default_button(form);
}
```

Calls `default_button(form)` to find the first submit `Tag::Button` inside `form` in tree order. Returns `nullptr` if `form` is null or contains only non-submit buttons (such as `type="button"`).

```cpp
V2 wheel_delta(const platform::Event& e);
```

Converts a platform wheel event `e` into logical scroll pixels (`+y` scrolls down and moves content up, inverting `e.wheel.y`).

- **Windows and Linux**: scales wheel deltas by `100.0f` logical px per notch; when `platform::ModShift` is held and `x == 0`, swaps the vertical delta into `x` (`y = 0`) for horizontal scrolling.
- **macOS**: scales precise (trackpad) deltas by `10.0f` and line notches by `40.0f`, without swapping `Shift` (the OS handles Shift+wheel axis conversion directly).

Example (`wheel_delta.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(const platform::Event& e) {
  return wheel_delta(e);
}
```

Calls `wheel_delta(e)` on a `const platform::Event&` to convert raw platform wheel units into logical-pixel scroll deltas `{dx, dy}` (positive `y` scrolling down), normalized for platform notch scaling, touchpad precision, and Shift-wheel horizontal conversion.

```cpp
bool press_active(const Document* doc, u32 press);
```

Returns `true` if press token `press` (taken from `Event::press` on `PointerDown`) is still eligible to activate its control on `doc` (`doc` must be non-null; returns `false` for `press == 0` or before event state exists). Checks both the primary pointer and secondary touch/pen contacts. Becomes `false` upon button release, a newer press of the same pointer, cancellation (window focus loss, capture loss, touch pan), pressing `Escape`, `end_press_on`, or the target becoming disabled or inert (even if re-enabled later).

```cpp
void end_press_on(Document* doc, const Element* el);
```

Ends activation (`press_active` becomes `false`) for every ongoing press on `doc` (primary pointer or any secondary touch/pen contact) whose press target is `el` or a descendant of `el`. Safe no-op if `doc`, `el`, or event state is null. Use this when a control's committed state changes mid-press (for example a select changing value or a panel closing) so pending handlers do not activate on the stale press.

Example (`dismiss_press.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

void example(Document* doc, const Event& press, const Element* removed_panel) {
  if (press_active(doc, press.press)) end_press_on(doc, removed_panel);
}
```

Checks `press_active(doc, press.press)` for an incoming `PointerDown` token and calls `end_press_on(doc, removed_panel)` so any active presses originating inside `removed_panel` cannot trigger activations after the panel closes.

```cpp
bool focus_into_view(Document* doc, Element* el, Element* root = nullptr);
```

Moves focus to `el` with `visible = true` (`focus(doc, el, true)`) on `doc` (`doc` must be non-null) and, if `doc`, `el`, and optional `root` survived focus handlers and `doc->focus == el`, reveals `el` via `scroll_into_view(el)`. Returns `true` only if `doc`, `el`, and `root` are still alive and `el` still holds focus after `Scroll` handlers run; callers should not dereference released elements when it returns `false`.

```cpp
bool scroll_rect_into_view(Element* el, Rect r, ScrollAlign align = ScrollAlign::Nearest);
```

Walks scroll containers along `el`'s containing-block chain (`el` must be non-null, UI thread) to reveal rectangle `r` (window logical pixels, such as a caret line inside a text box), aligning vertically per `align` (`ScrollAlign::Nearest` by default; `Start`, `Center`, `End`) and minimally (`Nearest`) horizontally. Translates `r` by each container's actual scroll delta while ascending, interrupts active motion on visited containers, stops safely if a `Scroll` handler destroys `el`, a container, or `doc`, and returns `true` if any container scrolled.

Example (`reveal.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

bool focus_item(Document* doc, Element* item) { return focus_into_view(doc, item); }
bool reveal_line(Element* field, Rect window_line) {
  return scroll_rect_into_view(field, window_line, ScrollAlign::Nearest);
}
```

Demonstrates both reveal helpers: `focus_item` focuses a keyboard-navigated item and scrolls it into view safely via `focus_into_view`, while `reveal_line` scrolls enclosing containers with `scroll_rect_into_view` so a window-coordinate text line rectangle becomes visible.

```cpp
constexpr u32 kPrimaryPointer = ~0u;
```

Sentinel pointer ID (`~0u`) accepted by `set_pointer_capture` and `release_pointer_capture` to address the primary pointer (the mouse, or whichever touch/pen contact initiated the primary press) without passing an explicit `Event::pointer.id`.

Example (`primary_capture.inc`):

```cpp
#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

void example(Document* doc) { release_pointer_capture(doc, kPrimaryPointer); }
```

Calls `release_pointer_capture(doc, kPrimaryPointer)` to explicitly release pointer capture on the primary pointer (equivalent to omitting the optional third parameter). Pass `e.pointer.id` instead when managing multi-touch secondary contacts.
