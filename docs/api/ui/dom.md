# `ui/dom.h`

Core element tree data structures (`Tag`, `Attr`, `Unit`, `State`, `Element`, `Document`), UI events (`EventType`, `Event`, `Handler`), and style/attribute/scroll helpers (`computed_style`, `find_attr`, `ScrollAlign`).

`ui/dom.h` is the shared element-tree contract between reconciliation (`ui/tree.h`), the style cascade (`ui/cascade.h`), layout (`ui/layout.h`), paint (`ui/paint.h`), animations (`ui/anim.h`), and event dispatch (`ui/events.h`). Elements persist across frames so each module caches its results on the element and recomputes only dirty subtrees. All tree reads and mutations must occur on the UI thread (enforced with panics in debug builds on mounted elements).

Public signatures share `u8`, `u32`, `u64`, `i32`, `f64` (`base/core.h`), `Str` (`base/str.h`), `V2` (`base/math.h`), `Fn` (`base/fn.h`), `Style` (`ui/style.h`), and `platform::Key`, `platform::MouseButton`, `platform::PointerInfo` (`platform/platform.h`).

```cpp
enum class Tag : u8 {
  Div, Span, Text, Icon, Img, Button, Input, TextArea, Label, A, P, H1, H2, H3, H4, H5, H6, Ul,
  Ol, Li, Nav, Header, Footer, Main, Section, Aside, Article, Form, Fieldset, Legend, Table,
  Caption, THead, TBody, TFoot, Tr, Th, Td, Code, Pre, Kbd, Hr, Strong, Em, Small, Blockquote,
  Dialog, Count
};
```

HTML-like element tag enum (`enum class Tag : u8`) identifying each `Element`'s semantic kind. Tags control built-in reset defaults (display and typography), utility selectors (such as `[&_svg]` matching `Tag::Icon`), default focusability (`Button`, `Input`, `TextArea`, and `A` with an `href` attribute), and default accessibility roles (`ui/a11y.h`).

- `Tag::Text` represents a text leaf (which may carry typography classes like a span; when its class string is empty it behaves as a text node whose pointer events target its parent).
- `Tag::Icon` represents a vector icon leaf whose icon ID lives in `Element::icon` (`ui/icons.h`).
- `Tag::Count` is a sentinel equal to the number of valid element tags (`47`, `Div` `0` through `Dialog` `46`), not a renderable tag.

Example (`type_Tag.inc`):

```cpp
#include "ui/dom.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = Tag::Div;
```

Declares a `constexpr` constant `Tag::Div`, the default container tag created by `div`. Pass `Tag` values to `el(tag, classes, ...)` or compare against `el->tag` when inspecting mounted elements.

```cpp
struct Attr {
  Str name;
  Str value;
};
```

Non-owning attribute pair `{Str name, Str value}` stored on an `Element` (`"data-state"`, `"aria-invalid"`, `"role"`, `"id"`, `"type"`, `"placeholder"`, etc.). Boolean attributes such as `"disabled"` are represented by presence with an empty `value` (`""`). Attribute names beginning with `"--"` define inline CSS custom properties (for example `"--sidebar-width"` with value `"16rem"`).

Example (`type_Attr.inc`):

```cpp
#include "ui/dom.h"

using namespace iw;
using namespace iw::ui;

auto example(const Attr& value) { return value.name; }
```

Reads `value.name` from a `const Attr&` reference. Both `name` and `value` are non-owning `Str` views whose backing memory remains valid until the tree updates the element's attributes or destroys the element.

```cpp
enum class Unit : u8 {
  Percent
};
```

Unit tag (`enum class Unit : u8`) for element-local numeric CSS custom properties attached with `Node::style_num(name, value, unit)` (`ui/tree.h`), letting dynamic layout values such as resizable split percentages update without formatting strings or interning new styles. `Unit::Percent` is currently the only supported enumerator; `Node::style_num` ignores non-finite values or other unit values.

Example (`type_Unit.inc`):

```cpp
#include "ui/dom.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = Unit::Percent;
```

Declares a `constexpr` constant `Unit::Percent` for use with `Node::style_num("--panel-size", pct, Unit::Percent)`. Element-local numeric bindings update layout values such as resizable pane widths directly without formatting strings or interning new styles on every drag frame.

```cpp
enum State : u32 {
  StateHover = 1u << 0, StateActive = 1u << 1, StateFocus = 1u << 2, StateFocusVisible = 1u <<
  3, StateFocusWithin = 1u << 4, StateDisabled = 1u << 5, StateChecked = 1u << 6,
  StateIndeterminate = 1u << 7, StateReadOnly = 1u << 8, StateRequired = 1u << 9,
  StatePlaceholderShown = 1u << 10, StateOpen = 1u << 11, StateInvalid = 1u << 12, StateInert =
  1u << 13
};
```

Bitmask flags (`enum State : u32`, bits `0` through `13`) stored on `Element::state` driving pseudo-class style selectors (`hover:`, `active:`, `focus:`, `focus-visible:`, `focus-within:`, `disabled:`, `checked:`, `indeterminate:`, `read-only:`, `required:`, `placeholder-shown:`, `open:`, `invalid:`, and inertness).

- **Interaction bits** (maintained by `ui/events.h`): `StateHover` (pointer over element or descendant), `StateActive` (primary button pressed on element or descendant until release), `StateFocus`, `StateFocusVisible` (keyboard focus or any focused text input), and `StateFocusWithin` (element or descendant focused).
- **Attribute-derived bits** (maintained by `ui/tree.h`): `StateDisabled`, `StateChecked`, `StateIndeterminate`, `StateReadOnly`, `StateRequired`, `StateOpen`, and `StateInert` (excludes the element and its subtree from pointer hit testing, focus, and Tab order). `StateInvalid` is not auto-derived from attributes during reconciliation (accessibility queries in `ui/a11y.h` check `"aria-invalid"` alongside `StateInvalid`).
- **Input state**: `StatePlaceholderShown` is maintained by text controls (`Input` and `TextArea`).

Example (`type_State.inc`):

```cpp
#include "ui/dom.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = State::StateHover;
```

Declares a `constexpr` constant `State::StateHover`. Test bits against `el->state` with bitwise AND, such as `(el->state & StateFocusVisible) != 0`, to inspect live interaction or form-control states on a mounted `Element`.

```cpp
enum class EventType : u8 {
  PointerDown, PointerUp, PointerMove, PointerEnter, PointerLeave, Click, DoubleClick, ContextMenu, Wheel, KeyDown, KeyUp, Text, Focus, Blur, FocusIn, FocusOut, Scroll, Input, Change, Submit, PointerCancel, SetRange, Count
};
```

Discriminant enum (`enum class EventType : u8`) identifying the kind of a UI `Event`.

- **Pointer and mouse**: `PointerDown`, `PointerUp`, `PointerMove`, `PointerEnter`, `PointerLeave`, `PointerCancel` (press ended without release, such as window focus loss or capture loss; targets capture owner then bubbles), `Click`, `DoubleClick`, `ContextMenu`, `Wheel`.
- **Keyboard and text**: `KeyDown`, `KeyUp`, `Text`.
- **Focus and scroll**: `Focus`, `Blur`, `FocusIn`, `FocusOut`, `Scroll`.
- **Controls, forms, and assistive input**: `Input` (value changed; `Event::text` holds the new value already on the element), `Change` (value committed on blur or Enter and differs from last committed value), `Submit` (form submitted; `Event::related` is the submit button or `nullptr`), and `SetRange` (assistive range update carrying `Event::value`; handler calls `prevent_default()` to accept).
- **Bubbling**: `PointerEnter`, `PointerLeave`, `Focus`, `Blur`, `Scroll`, and `SetRange` do not bubble; all other event types bubble. `EventType::Count` is the sentinel count (`22`), not an event kind.

Example (`type_EventType.inc`):

```cpp
#include "ui/dom.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = EventType::PointerDown;
```

Declares a `constexpr` constant `EventType::PointerDown`. Pass an `EventType` when constructing a `Handler`, registering a document listener via `add_document_listener`, or checking `e.type` inside a shared event callback.

```cpp
struct Event {
  EventType type = EventType::Click;
  Element* target = nullptr;
  Element* current = nullptr;
  Element* related = nullptr;
  V2 pos;
  V2 delta;
  platform::Key key = platform::Key::Unknown;
  u8 mods = 0;
  bool repeat = false;
  platform::MouseButton button = platform::MouseButton::None;
  u8 clicks = 0;
  platform::PointerInfo pointer;
  u32 press = 0;
  u64 time = 0;
  Str text;
  f64 value = 0;
  bool stopped = false;
  bool prevented = false;
  bool click_release_target = false;
  void stop_propagation();
  void prevent_default();
};
```

Mutable event payload delivered to element `Handler` callbacks and document listeners during capture (root down to `target`) and bubble (`target` up to root) dispatch (`ui/events.h`).

- **Routing**: `type` (default `EventType::Click`), `target` (originating element, or `nullptr` for document-level events over no element), `current` (element whose handler is currently executing, or `nullptr` inside document listeners), and `related` (the other element on `Focus`/`Blur`/`PointerEnter`/`PointerLeave`, or the submit button on `Submit`).
- **Pointer and wheel**: `pos` (window logical px), `delta` (`Wheel` scroll pixels, `+y` scrolls down / content moves up), `button` (mouse button; also set on `Focus`/`FocusIn` when a press default action moved focus), `clicks` (`1`, `2`, `3`..., or `0` for keyboard clicks), `pointer` (`platform::PointerInfo`: mouse id `0`, touch/pen ids, pressure, tilt), `press` (press token for `press_active()` on `PointerDown`/`PointerUp`, `0` when synthesized or superseded), and `click_release_target` (set on `PointerUp` to click the element under the release rather than the press-release common ancestor, unless the press was consumed).
- **Keyboard, text, range, and timing**: `key`, `mods` (`platform::Mod` bits), `repeat`, `text` (`Text` committed UTF-8; `Input`/`Change` control value), `value` (`SetRange` requested value), `time` (runtime clock in `time_ns` units).
- **Control flags**: `stopped` (set by `stop_propagation()`) and `prevented` (set by `prevent_default()`).

Example (`type_Event.inc`):

```cpp
#include "ui/dom.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Event& self) {
  return self.prevent_default();
}
```

Calls `self.prevent_default()` on a mutable `Event&` to suppress the event's built-in default action (such as focus movement on press, wheel scrolling, Tab navigation, or form submission) without halting propagation to ancestor handlers.

```cpp
// Event member
void stop_propagation();
```

Sets `stopped = true` on the `Event`. Remaining matching handlers already registered on the current element (or remaining document listeners in the current document-listener pass) still finish running, after which dispatch stops and no subsequent elements or passes receive the event. Does not affect `prevented` or default actions.

Example (`Event_stop_propagation.inc`):

```cpp
#include "ui/dom.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Event& self) {
  return self.stop_propagation();
}
```

Calls `self.stop_propagation()` on an `Event&` inside an element handler so ancestor handlers do not observe the event after the current element's own handlers finish running.

```cpp
// Event member
void prevent_default();
```

Sets `prevented = true` on the `Event`, instructing `ui/events.h` and callers of `events_handle` to skip the event's built-in default action (such as focusing on press, wheel scrolling, text insertion, Tab focus movement, button-press form submission, or acknowledging a `SetRange` value). Does not stop event propagation.

Example: `type_Event.inc`, above.

```cpp
struct Handler {
  EventType type = EventType::Click;
  bool capture = false;
  Fn<void(Event&)> fn;
};
```

Event listener descriptor attached to an `Element`: `type` (default `EventType::Click`), `capture` (`false` by default; when `true`, runs on the downward capture pass from root to `target` before bubbling handlers run from `target` up to root), and `fn` (`Fn<void(Event&)>`, skipped if empty).

Example (`type_Handler.inc`):

```cpp
#include "ui/dom.h"

using namespace iw;
using namespace iw::ui;

auto example(const Handler& value) { return value.type; }
```

Reads `value.type` from a `const Handler&` descriptor to inspect which `EventType` a registered element listener handles. Combine with `value.capture` to distinguish capture-phase listeners from target/bubble-phase listeners.

```cpp
struct Element {
  Element() = default;
  ~Element();
  Element* parent = nullptr;
  Element* first = nullptr;
  Element* last = nullptr;
  Element* next = nullptr;
  Element* prev = nullptr;
  u32 child_count = 0;
  Tag tag = Tag::Div;
  u32 state = 0;
  i32 tab_index = -1;
  bool focusable = false;
  u32 icon = 0;
  Str text;
  const Style* style = nullptr;
};
```

Persistent node in the UI element tree (non-copyable; owned and destroyed by the tree module).

- **Tree links**: `parent`, `first` (first child), `last` (last child), `next` / `prev` (siblings), and `child_count`.
- **Identity and interaction**: `tag` (default `Tag::Div`), `state` (`State` bitmask), `tab_index` (default `-1`: `>= 0` focusable and in tab order with positive values first; `-1` tag default; `< -1` focusable programmatically and on press but excluded from tab order), `focusable` (`false` by default), `icon` (icon ID for `Tag::Icon`), and `text` (text content for `Tag::Text`, or value for `Tag::Input`/`Tag::TextArea`).
- **Resolved style**: `style` holds the interned computed `Style*` read by layout, paint, and events, or the active animated style copy while transitions or keyframe animations run on the element (`nullptr` before first style resolution; past the 256-level nesting cutoff, the element at depth 257 receives a non-null interned `Display::None` sentinel style and unresolved descendants strictly below it remain `nullptr`). Use `computed_style(el)` when you need the underlying cascade style during animations.

Example (`type_Element.inc`):

```cpp
#include "ui/dom.h"

using namespace iw;
using namespace iw::ui;

auto example(const Element* el) {
  return computed_style(el);
}
```

Calls `computed_style(el)` on a `const Element*` to read the cascade's computed `Style*` regardless of whether an active transition or keyframe animation has temporarily replaced `el->style` with an animated copy.

```cpp
struct Document {
  Document() = default;
  Element* root = nullptr;
  Element* active = nullptr;
  Element* focus = nullptr;
  ~Document();
};
```

Root container owning an element tree and its per-document module state (one per window or headless test harness; non-copyable and non-movable). Exposes `root` (root `Element*`), `active` (currently pressed element), and `focus` (currently focused element). Its destructor retires any suspended in-flight event dispatches and shuts down per-document paint state if initialized.

Example (`type_Document.inc`):

```cpp
#include "ui/dom.h"

using namespace iw;
using namespace iw::ui;

auto example(const Document& value) { return value.root; }
```

Reads `value.root` from a `const Document&` to obtain the document's root `Element*`. Inspect `value.focus` and `value.active` similarly to check the currently focused or pressed element.

```cpp
IW_INLINE const Style* computed_style(const Element* el);
```

Returns the `const Style*` computed by the style cascade for `el` (`el` must be non-null) in O(1) time. While an animation or transition runs on `el` (`ui/anim.h`), `el->style` points to the animated copy while `computed_style(el)` returns the underlying cascade style; otherwise it returns `el->style`. Returns `nullptr` before first style resolution or for unresolved descendants strictly below the depth-257 `Display::None` cutoff element.

Example: `type_Element.inc`, above.

```cpp
inline const Attr* find_attr(const Element* el, Str name);
```

Linearly scans `el`'s attributes (`el` must be non-null) for an exact byte match on `name`, returning a pointer to the first matching `Attr` or `nullptr` if absent. Present boolean attributes (such as `"disabled"`) return a non-null `Attr*` whose `value` is empty. The returned pointer stays valid until the element's attributes change or the element is destroyed.

Example (`find_attr.inc`):

```cpp
#include "ui/dom.h"

using namespace iw;
using namespace iw::ui;

auto example(const Element* el) {
  return find_attr(el, "data-state");
}
```

Looks up `"data-state"` on a `const Element*` with `find_attr(el, "data-state")`. Check the returned `const Attr*` for null before reading `->value` (for example `"open"` or `"closed"` on disclosure and overlay elements).

```cpp
enum class ScrollAlign : u8 {
  Nearest, Start, Center, End
};
```

Target vertical alignment enum (`enum class ScrollAlign : u8`) used by `scroll_rect_into_view` (`ui/events.h`) and `scroll_to_index` (`ui/virtual_list.h`):

- `Nearest`: scroll the minimum distance needed to reveal the target (no scroll if already fully visible).
- `Start`: align the target's top edge with the scrollport's top edge.
- `Center`: center the target vertically within the scrollport.
- `End`: align the target's bottom edge with the scrollport's bottom edge.

Example (`alignment.inc`):

```cpp
#include "ui/dom.h"

using namespace iw;
using namespace iw::ui;

constexpr ScrollAlign example = ScrollAlign::Center;
```

Declares a `constexpr ScrollAlign` constant set to `ScrollAlign::Center`, suitable for passing to `scroll_rect_into_view` or `scroll_to_index` when centering a revealed item or search match in the viewport.
