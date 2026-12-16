# `ui/testing.h`

Headless, user-centric component testing toolkit in namespace `iw::ui::testing` built on the full `Runtime` frame pipeline (`ui/runtime.h`): styles, real text shaping and layout, paint, accessibility queries, event dispatch, text editing, fake timers, system theme/window-frame simulation, and optional CPU pixel readback (`gpu::Backend`).

- **Mounting and driving time (`Screen`, `ScreenOptions`, `UnknownClass`)**: construct a `Screen` with a deterministic fake nanosecond clock (starting at `1000000000` ns), mount a component with `mount`, flush renders/effects/images with `act()` and `load_images()`, step timers and 60 Hz animations with `advance(ms)`, and inspect `doc`, `ui`, `clipboard`, `primary`, IME callbacks, window chrome, hit regions, and `window_commands`.
- **Finding elements like a user (`Queries`, `Match`, `Role`, `role_of`, `role_name`, `text_content`, `accessible_name`, `is_disabled`, `value`)**: query by visible text, accessibility role and name, associated form label, placeholder, or `data-testid` across the whole document or scoped via `within(el)`.
- **Simulating input and inspecting results**: send hit-tested pointer, touch, pen, wheel, focus, keyboard, text-typing, and static-selection operations, inspect border boxes (`box`), vertical label centering (`expect_text_centered`), rendered device pixels (`pixel`), debug render sequences (`expect_rendered`), and stable markup snapshots (`debug`).

Public signatures and examples share `u8`, `u32`, `u64`, `i32`, `f32`, `f64`, `usize`, `IW_PRINTF` (`base/core.h`), `Str`, `String` (`base/str.h`), `Array`, `Slice` (`base/array.h`), `Fn` (`base/fn.h`), `V2`, `Rect`, `Color` (`base/math.h`), `gpu::Backend` (`gpu/gpu.h`), `text::FontCollection` (`text/fonts.h`), `platform::EventKind`, `platform::Key`, `platform::MouseButton`, `platform::PointerInfo`, `platform::PointerType`, `platform::HitRegion`, `platform::HitArea`, `platform::SystemTheme`, `platform::WindowFrame` (`platform/platform.h`), `Document`, `Element`, `Tag`, `Event`, `StateDisabled`, `is_text_node` (`ui/dom.h`), `WindowCommand` (`ui/window.h`), `Runtime` (`ui/runtime.h`), `DatePicker` (`ui/components/date_picker.h`), and `Ui`, `Node`, `Site`, `LibraryComponent`, `ComponentProps` (`ui/tree.h`), plus `Ui` helpers `el`, `txt`, and `fmt`.

```cpp
enum class Match : u8 {
  Exact, Substring
};
```

`u8` enum controlling text comparison in `Queries` methods (`*_by_text`, `*_by_role`, `*_by_label_text`, `*_by_placeholder`). Before comparing, both the element's string and the wanted string are whitespace-normalized: runs of ASCII whitespace (`' '`, `'\t'`, `'\n'`, `'\r'`, `'\f'`, `'\v'`) collapse to a single space and leading/trailing whitespace is trimmed.

- `Match::Exact` (default): normalized strings must match byte-for-byte.
- `Match::Substring`: normalized wanted string must occur anywhere inside the normalized actual string.

`*_by_test_id` does not take a `Match` argument and compares `data-testid` verbatim without whitespace normalization.

Example (`type_Match.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

constexpr auto example = Match::Exact;
```

Selects `Match::Exact` as a `constexpr` query mode value for strict whitespace-normalized equality matching in `Queries` lookups (`get_by_text`, `get_by_role`, `get_by_label_text`, and `get_by_placeholder`) when substring matches should be rejected.

```cpp
using ::iw::ui::Role;
```

Re-export of `::iw::ui::Role` (`ui/a11y.h`) into `iw::ui::testing` so test files using `iw::ui::testing` can pass accessibility roles (`Role::Button`, `Role::Textbox`, `Role::Alert`, and other `Role` values) to `*_by_role` queries without extra namespace qualification.

Example (`type_Role.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

auto example() {
  return role_name(Role::Alert);
}
```

Calls `role_name(Role::Alert)` using the re-exported `Role` enum and `role_name` helper from `iw::ui::testing` to obtain the lowercase canonical accessibility role name string (`"alert"`) without qualifying `iw::ui::`.

```cpp
using ::iw::ui::role_of;
```

Re-export of `::iw::ui::role_of` (`ui/a11y.h`) returning an element's effective `Role` (explicit `role` attribute if recognized, otherwise the implicit role derived from `Element::tag` and attributes such as `type` or `href`).

Example (`role_of.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

auto example(const Element* el) {
  return role_of(el);
}
```

Calls `role_of(el)` on a `const Element*` inside a test to inspect the effective accessibility `Role` resolved from the element's explicit `role` attribute or implicit tag mapping.

```cpp
using ::iw::ui::role_name;
```

Re-export of `::iw::ui::role_name` (`ui/a11y.h`) mapping a `Role` enum value to its lowercase canonical name string (for example `"button"` or `"alert"`), used in assertions and query diagnostics.

Example: `type_Role.inc`, above.

```cpp
String text_content(const Element* el);
```

Concatenates `Element::text` across all `Tag::Text` nodes in `el`'s subtree in tree order (including hidden descendants). Returns an empty `String` when `el` is `nullptr` or contains no text nodes.

Example (`text_content.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

auto example(const Element* el) {
  return text_content(el);
}
```

Calls `text_content(el)` on a `const Element*` to collect the raw concatenated text of all `Tag::Text` descendants in the subtree as an owned `String` for test assertions.

```cpp
String accessible_name(const Element* el);
```

Computes `el`'s accessibility name via `access_name(nullptr, el, &out)` (`ui/a11y.h`), following the full precedence chain (`aria-labelledby`, `aria-label`, associated `<label>` for form controls, `alt`, content for content-named roles, `title`, `placeholder`). Returns an empty `String` for `nullptr` or unnamed elements.

Example (`accessible_name.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

auto example(const Element* el) {
  return accessible_name(el);
}
```

Calls `accessible_name(el)` on a `const Element*` to compute the exact label string that assistive technologies announce and that `*_by_role` queries compare against their optional `name` argument.

```cpp
bool is_disabled(const Element* el);
```

Returns `true` when `el` is non-null and either `(el->state & StateDisabled) != 0` (native `disabled` state) or the element carries `aria-disabled="true"`. Returns `false` for `nullptr`. Inspects only `el`'s own disabled state, not ancestors.

Example (`is_disabled.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

auto example(const Element* el) {
  return is_disabled(el);
}
```

Calls `is_disabled(el)` on a `const Element*` to assert whether a button, input, or custom widget exposes native `StateDisabled` or `aria-disabled="true"` directly on itself (not inherited from an ancestor).

```cpp
Str value(const Element* el);
```

Returns a non-owning `Str` view of `el->text` when `el` is a `Tag::Input` or `Tag::TextArea` (its editable value, not placeholder or display text). Returns an empty `Str` for `nullptr` or any other tag. Read or copy the returned view before editing or unmounting `el`, because `el` owns the underlying bytes.

Example (`value.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

auto example(const Element* el) {
  return value(el);
}
```

Calls `value(el)` on a `const Element*` to inspect the live text value of an `<input>` or `<textarea>` control before further edits or unmounting invalidate the borrowed `Str`.

```cpp
struct Queries {
  Element* get_by_text(Str text, Match m = Match::Exact) const;
  Element* query_by_text(Str text, Match m = Match::Exact) const;
  Array<Element*> get_all_by_text(Str text, Match m = Match::Exact) const;
  Array<Element*> query_all_by_text(Str text, Match m = Match::Exact) const;
  Element* get_by_role(Role role, Str name = {}, Match m = Match::Exact) const;
  Element* query_by_role(Role role, Str name = {}, Match m = Match::Exact) const;
  Array<Element*> get_all_by_role(Role role, Str name = {}, Match m = Match::Exact) const;
  Array<Element*> query_all_by_role(Role role, Str name = {}, Match m = Match::Exact) const;
  Element* get_by_label_text(Str text, Match m = Match::Exact) const;
  Element* query_by_label_text(Str text, Match m = Match::Exact) const;
  Element* get_by_placeholder(Str text, Match m = Match::Exact) const;
  Element* query_by_placeholder(Str text, Match m = Match::Exact) const;
  Element* get_by_test_id(Str id) const;
  Element* query_by_test_id(Str id) const;
  Element* root() const;
};
```

Scoped query handle over a subtree (`scope` when non-null, otherwise `screen->doc.root`). `Screen` inherits publicly from `Queries` for document-wide queries, and `Screen::within(el)` returns a `Queries` scoped to `el`.

All four query prefixes follow consistent error reporting via `Screen::fail`:

- `get_by_*`: requires exactly one match; fails with a tree dump on `0` matches and fails with a match count on `2+` matches, returning `nullptr` on failure.
- `query_by_*`: returns `nullptr` quietly on `0` matches, returns the match on `1`, and fails (returning `nullptr`) on `2+` matches.
- `get_all_by_*`: returns all matches in pre-order DFS; fails with a tree dump when `0` match.
- `query_all_by_*`: returns all matches in pre-order DFS; never fails (returns an empty `Array` on `0` matches).

Unstyled `Tag::Text` nodes (`is_text_node`, `ui/dom.h`) contribute text to their parent and are never returned directly by text or role queries; styled `Tag::Text` elements (with classes) match and return themselves.

Example (`type_Queries.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

Element* example(const Queries& region) { return region.get_by_role(Role::Button, "Save"); }
```

Queries a scoped `const Queries& region` (such as one returned by `screen.within(dialog)`) with `region.get_by_role(Role::Button, "Save")` to locate the unique visible `"Save"` button inside that specific subtree without matching outer controls.

```cpp
// Queries member
Element* get_by_text(Str text, Match m = Match::Exact) const;
```

Finds the unique non-text-node element in the scope whose direct own text (for styled `Tag::Text`: its `text`; for any other tag: concatenation of direct `is_text_node` children, non-empty) matches `text` under `m` (default `Match::Exact`). Reports an error through `screen->fail` and returns `nullptr` if zero or multiple elements match.

Example (`Queries_get_by_text.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(const Queries& self) {
  return self.get_by_text("Notes");
}
```

Calls `self.get_by_text("Notes")` on a `const Queries&` to require a single element whose normalized direct text equals `"Notes"`, failing the test if none or more than one matches.

```cpp
// Queries member
Element* query_by_text(Str text, Match m = Match::Exact) const;
```

Like `get_by_text`, matches non-empty normalized direct own text under `m`, returning `nullptr` without reporting an error when zero elements match. Still calls `screen->fail` and returns `nullptr` if two or more elements match.

Example (`Queries_query_by_text.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(const Queries& self) {
  return self.query_by_text("Notes");
}
```

Calls `self.query_by_text("Notes")` on a `const Queries&` to probe for an optional `"Notes"` element, returning `nullptr` silently when absent and calling `screen->fail` only on ambiguous multiple matches.

```cpp
// Queries member
Array<Element*> get_all_by_text(Str text, Match m = Match::Exact) const;
```

Returns an `Array<Element*>` of every non-text-node element in the scope (pre-order DFS) whose non-empty direct own text matches `text` under `m`. Reports an error with a subtree dump via `screen->fail` if no element matches.

Example (`Queries_get_all_by_text.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(const Queries& self) {
  return self.get_all_by_text("Notes");
}
```

Calls `self.get_all_by_text("Notes")` on a `const Queries&` to collect one or more elements matching `"Notes"` in document order, reporting a failure with an indented markup dump when none exist.

```cpp
// Queries member
Array<Element*> query_all_by_text(Str text, Match m = Match::Exact) const;
```

Returns an `Array<Element*>` of all non-text-node elements in the scope whose non-empty direct own text matches `text` under `m`. Never reports an error; returns an empty `Array` when no elements match.

Example (`Queries_query_all_by_text.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(const Queries& self) {
  return self.query_all_by_text("Notes");
}
```

Calls `self.query_all_by_text("Notes")` on a `const Queries&` to gather zero or more elements matching `"Notes"` in document order without calling `screen->fail` when the returned `Array` is empty.

```cpp
// Queries member
Element* get_by_role(Role role, Str name = {}, Match m = Match::Exact) const;
```

Finds the unique accessible element in the scope with `role_of(el) == role` and (when `name` is non-empty) `accessible_name(el)` matching `name` under `m`. Skips unstyled text nodes and any element with `hidden` or `aria-hidden="true"` on itself or an ancestor. Fails on zero or multiple matches.

Example (`Queries_get_by_role.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(const Queries& self) {
  return self.get_by_role(Role::Alert);
}
```

Calls `self.get_by_role(Role::Alert)` on a `const Queries&` with an omitted name filter to require a single visible, accessible alert element in the current query scope, failing on zero or multiple matches.

```cpp
// Queries member
Element* query_by_role(Role role, Str name = {}, Match m = Match::Exact) const;
```

Like `get_by_role`, searches accessible elements matching `role` and optional `name` under `m`, returning `nullptr` quietly when zero elements match and failing only when multiple elements match.

Example (`Queries_query_by_role.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(const Queries& self) {
  return self.query_by_role(Role::Alert);
}
```

Calls `self.query_by_role(Role::Alert)` on a `const Queries&` to check whether a visible alert is currently rendered, returning `nullptr` silently when absent and failing only if multiple alerts match.

```cpp
// Queries member
Array<Element*> get_all_by_role(Role role, Str name = {}, Match m = Match::Exact) const;
```

Returns all accessible elements in the scope matching `role` and optional `name` under `m` in pre-order DFS. Calls `screen->fail` with a subtree dump if no matching element exists.

Example (`Queries_get_all_by_role.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(const Queries& self) {
  return self.get_all_by_role(Role::Alert);
}
```

Calls `self.get_all_by_role(Role::Alert)` on a `const Queries&` to collect every visible, accessible alert element in the scope in document order, calling `screen->fail` with a tree dump if zero alerts are found.

```cpp
// Queries member
Array<Element*> query_all_by_role(Role role, Str name = {}, Match m = Match::Exact) const;
```

Returns all accessible elements in the scope matching `role` and optional `name` under `m` in pre-order DFS, returning an empty `Array` without failing when zero elements match.

Example (`Queries_query_all_by_role.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(const Queries& self) {
  return self.query_all_by_role(Role::Alert);
}
```

Calls `self.query_all_by_role(Role::Alert)` on a `const Queries&` to enumerate all visible, accessible alerts in the scope in document order, returning an empty `Array` cleanly without failing when none exist.

```cpp
// Queries member
Element* get_by_label_text(Str text, Match m = Match::Exact) const;
```

Finds the unique control labelled by `text` under `m` via two deduplicated paths: `<label>` elements whose full `text_content` matches `text` (resolving `for="<id>"` from the document root, or otherwise the first descendant `Input`, `TextArea`, or `Button`), and non-`<label>`, non-text-node elements with matching `aria-label` or `aria-labelledby` (whitespace-separated IDs joined by spaces). Fails on zero or multiple matches.

Example (`Queries_get_by_label_text.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(const Queries& self) {
  return self.get_by_label_text("Notes");
}
```

Calls `self.get_by_label_text("Notes")` on a `const Queries&` to locate the single form control associated with a `"Notes"` `<label>` element (`for` or nested), `aria-label`, or `aria-labelledby` target, failing if absent or duplicated.

```cpp
// Queries member
Element* query_by_label_text(Str text, Match m = Match::Exact) const;
```

Optional counterpart to `get_by_label_text`: returns the single control labelled by `text` under `m`, returns `nullptr` quietly when none matches, and calls `screen->fail` when two or more distinct controls match.

Example (`Queries_query_by_label_text.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(const Queries& self) {
  return self.query_by_label_text("Notes");
}
```

Calls `self.query_by_label_text("Notes")` on a `const Queries&` to probe for an optional form control labelled `"Notes"`, returning `nullptr` quietly when absent while still reporting multiple ambiguous matches via `screen->fail`.

```cpp
// Queries member
Element* get_by_placeholder(Str text, Match m = Match::Exact) const;
```

Finds the unique element in the scope carrying a `placeholder` attribute whose whitespace-normalized value matches `text` under `m` (default `Match::Exact`). Reports an error and returns `nullptr` on zero or multiple matches.

Example (`Queries_get_by_placeholder.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(const Queries& self) {
  return self.get_by_placeholder("Notes");
}
```

Calls `self.get_by_placeholder("Notes")` on a `const Queries&` to locate the single text field or input declaring a `"Notes"` `placeholder` attribute under exact normalized matching, failing if missing or duplicated.

```cpp
// Queries member
Element* query_by_placeholder(Str text, Match m = Match::Exact) const;
```

Optional counterpart to `get_by_placeholder`: returns the unique element with a matching `placeholder` attribute under `m`, returns `nullptr` silently when absent, and reports an error on multiple matches.

Example (`Queries_query_by_placeholder.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(const Queries& self) {
  return self.query_by_placeholder("Notes");
}
```

Calls `self.query_by_placeholder("Notes")` on a `const Queries&` to probe for an element carrying a `"Notes"` `placeholder` attribute, returning `nullptr` silently when absent and failing only on multiple matches.

```cpp
// Queries member
Element* get_by_test_id(Str id) const;
```

Finds the unique element in the scope whose `data-testid` attribute equals `id` verbatim (exact byte equality, no whitespace normalization). Prefer role, label, or text queries when user-visible semantics exist; use `data-testid` as an escape hatch. Fails on zero or multiple matches.

Example (`Queries_get_by_test_id.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(const Queries& self) {
  return self.get_by_test_id("Notes");
}
```

Calls `self.get_by_test_id("Notes")` on a `const Queries&` to require a single element with exact unnormalized `data-testid="Notes"` in the query scope, calling `screen->fail` if absent or duplicated.

```cpp
// Queries member
Element* query_by_test_id(Str id) const;
```

Optional counterpart to `get_by_test_id`: compares `data-testid` verbatim against `id` without whitespace normalization, returning `nullptr` quietly on zero matches and calling `screen->fail` (returning `nullptr`) when two or more elements match.

Example (`Queries_query_by_test_id.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(const Queries& self) {
  return self.query_by_test_id("Notes");
}
```

Calls `self.query_by_test_id("Notes")` on a `const Queries&` to probe for an element with exact `data-testid="Notes"`, returning `nullptr` silently when absent and failing only on ambiguous multiple matches.

```cpp
// Queries member
Element* root() const;
```

Returns the root `Element*` searched by this `Queries` handle: `scope` when non-null (as constructed by `Screen::within`), otherwise `screen->doc.root` when `screen` is non-null, or `nullptr` if both are unset.

Example (`Queries_root.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(const Queries& self) {
  return self.root();
}
```

Calls `self.root()` on a `const Queries&` to inspect the subtree root `Element*` currently searched by the query handle (`scope` for a `within(el)` view, or `screen->doc.root` for a full `Screen`).

```cpp
struct UnknownClass {
  Str token;
  Str component;
};
```

Record of one unrecognized utility class token encountered while styling elements on a `Screen`:

- `token`: the unrecognized class token text (for example `"text-forground"`).
- `component`: in `IW_DEBUG` builds, attribution including the component and element path where the token appeared; empty in release builds.

The `Str` fields point into strings owned by the `Screen` and remain valid across unmounts until the `Screen` is destroyed; re-query `Screen::unknown_classes()` after rendering.

Example (`type_UnknownClass.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

auto example(const UnknownClass& value) { return value.token; }
```

Reads `value.token` from a `const UnknownClass&` entry returned by `Screen::unknown_classes()` to inspect the exact unrecognized utility class token captured during style resolution (paired with `value.component` attribution in `IW_DEBUG` builds).

```cpp
struct ScreenOptions {
  V2 viewport = {1024, 768};
  f32 scale = 1;
  bool pixels = false;
  bool animate = false;
  bool fail_on_unknown_classes = true;
  text::FontCollection* fonts = nullptr;
};
```

Configuration passed to `Screen(const ScreenOptions& o)`:

- `viewport` (`{1024, 768}`): initial logical viewport size in px.
- `scale` (`1`): initial device pixels per logical pixel.
- `pixels` (`false`): when `true`, creates a CPU software rasterizer (`gpu::Backend*`, stored in `Screen::canvas`) sized to `ceilf(viewport * scale)` so `Screen::pixel(x, y)` can read rendered pixels.
- `animate` (`false`): controls `rt.options.instant_animations = !o.animate`. When `false`, transitions, finite keyframe animations, and animated scrolls snap directly to their end states while infinite keyframe animations continue running; when `true`, `advance(ms)` steps 60 Hz animation frames on the fake clock.
- `fail_on_unknown_classes` (`true`): when `true`, `~Screen()` reports any unrecognized utility classes collected during the test via `fail(...)` (showing up to 8 tokens plus remaining count), or panics (`IW_PANIC`) if `on_error` is unset. Set to `false` in tests that intentionally assert on `unknown_classes()`.
- `fonts` (`nullptr`): optional `text::FontCollection*` borrowed for the `Screen`'s lifetime; `nullptr` uses the default system font collection.

Example (`type_ScreenOptions.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

auto example(const ScreenOptions& value) { return value.viewport; }
```

Reads `value.viewport` from a `const ScreenOptions&` configuration struct to inspect the logical viewport dimensions in px (`{1024, 768}` by default) that `Screen` passes to `Runtime::resize` on startup.

```cpp
struct Screen : Queries {
  Runtime rt;
  Document& doc;
  Ui& ui;
  u64 clock = 1000000000;
  u32 frames_requested = 0;
  u32 chrome_changes = 0;
  Array<platform::HitRegion> hit_regions;
  u32 hit_region_changes = 0;
  Array<WindowCommand> window_commands;
  gpu::Backend* canvas = nullptr;
  Fn<void(const char*)> on_error;
  String clipboard, primary;
  bool ime_enabled = true;
  Rect ime_rect;
  u32 ime_rect_calls = 0;
  u32 ime_finishes = 0;
  Screen();
  explicit Screen(const ScreenOptions& o);
  ~Screen();
  Slice<const UnknownClass> unknown_classes() const;
  template<auto F> void mount(const detail::ComponentProps<F>& props = {});
#if IW_DEBUG
  bool expect_rendered(Slice<const Str> names) const;
  template<usize N> bool expect_rendered(const Str (&names)[N]) const;
#endif
  template<typename P> void mount(Node* (*fn)(const P&), const P& props);
  void mount(Node* (*fn)());
  template<auto F> void mount(const LibraryComponent<F>&, const detail::ComponentProps<F>& props = {});
  void act();
  bool hold_images = false;
  void load_images();
  void advance(f64 ms);
  void resize(V2 viewport, f32 scale = 1);
  void system_theme(const platform::SystemTheme& theme);
  void window_frame(const platform::WindowFrame& f);
  platform::HitArea hit_area(V2 p) const;
  Queries within(Element* el);
  void click(Element* el);
  void double_click(Element* el);
  void triple_click(Element* el);
  void press(Element* el, platform::MouseButton button);
  void hover(Element* el);
  void unhover();
  void focus(Element* el);
  void blur();
  void tab(bool shift = false);
  void key(platform::Key k, u8 mods = 0);
  void type(Element* el, Str text);
  void pointer_move(V2 pos);
  void click_at(V2 pos);
  void pointer_down(V2 pos, platform::MouseButton button = platform::MouseButton::Left);
  void pointer_up(V2 pos, platform::MouseButton button = platform::MouseButton::Left);
  void drag(Element* el, V2 by, u32 steps = 10, f64 ms = 160);
  void drag_at(V2 from, V2 by, u32 steps = 10, f64 ms = 160);
  void wheel(Element* el, V2 notches);
  void touch_down(u32 id, V2 pos);
  void touch_move(u32 id, V2 pos);
  void touch_up(u32 id, V2 pos);
  void touch_cancel(u32 id, V2 pos);
  void pointer_input(platform::EventKind kind, V2 pos, const platform::PointerInfo& pointer, platform::MouseButton button = platform::MouseButton::Left);
  void dispatch(Event& e);
  bool select_text(Element* el, u32 from, u32 to);
  String selected_text() const;
  Rect box(const Element* el) const;
  bool expect_text_centered(Element* el, f32 tolerance = 2);
  Color pixel(i32 x, i32 y);
  String debug(const Element* el = nullptr) const;
  void fail(const char* format, ...) const IW_PRINTF(2, 3);
  mutable String last_error;
  mutable u32 errors = 0;
};
```

Non-copyable headless test harness (inheriting publicly from `Queries`) that owns a full `Runtime rt` (aliased by `doc` and `ui`) driven by a fake nanosecond clock (`clock`, starting at `1000000000` ns) and manual deterministic image completion (`doc.manual_images = true`).

Constructor wires all runtime and text-input host callbacks into public observable state:

- `frames_requested`: count of `ui.options.request_frame` invocations.
- `chrome_changes`: count of `Runtime::on_chrome` notifications (`rt.chrome` holds the latest `WindowChrome`).
- `hit_regions`, `hit_region_changes`: latest reported `platform::HitRegion` slice and notification count.
- `window_commands`: ordered log of `WindowCommand` requests emitted by UI chrome (such as `TitleBar` buttons).
- `canvas`: optional CPU rasterizer `gpu::Backend*` when `ScreenOptions::pixels` is `true` (null otherwise).
- `on_error`: error sink invoked by `fail(...)` for query, event, assertion, and teardown errors; the callback and any state it captures must remain valid through `~Screen()`.
- `clipboard`, `primary`: private in-memory clipboard and primary selection buffers wired to `TextInputHost`.
- `ime_enabled` (`true`), `ime_rect`, `ime_rect_calls`, `ime_finishes`: recorded input-method state and call counters.
- `last_error`, `errors`: most recent error message and cumulative error count.

`~Screen()` unmounts `ui` while `canvas` is still live, detaches the unknown-class sink, checks `fail_on_unknown_classes` (calling `fail(...)` or panicking if `on_error` is unset), detaches `canvas` from `rt`, and destroys `canvas`.

Example (`type_Screen.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

void example() {
  Screen screen;
  screen.mount(+[]() { return el(Tag::Button, "", "Save"); });
  screen.click(screen.get_by_role(Role::Button, "Save"));
}
```

Constructs a default `Screen`, mounts a button component returning `el(Tag::Button, "", "Save")`, locates the button with `get_by_role(Role::Button, "Save")`, and clicks it through the full hit-tested event pipeline.

```cpp
// Screen member
Slice<const UnknownClass> unknown_classes() const;
```

Returns a `Slice<const UnknownClass>` of every unrecognized utility class token collected on this `Screen` so far. Re-query after rendering because subsequent frames may append and reallocate the backing array; the underlying `Str` bytes belong to `Screen` and survive unmount. Typically used with `ScreenOptions{.fail_on_unknown_classes = false}`.

Example (`Screen_unknown_classes.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(const Screen& self) {
  return self.unknown_classes();
}
```

Calls `self.unknown_classes()` on a `const Screen&` (typically constructed with `fail_on_unknown_classes = false`) to inspect the `Slice<const UnknownClass>` of unrecognized utility class tokens recorded during style resolution.

```cpp
// Screen member
template<typename P> void mount(Node* (*fn)(const P&), const P& props);
```

Props-taking function-pointer overload `template<typename P> void mount(Node* (*fn)(const P&), const P& props)` (accepting an optional `Site` parameter in `IW_DEBUG` builds). Calls `rt.mount(...)` and immediately runs `act()` so the first frame, styles, layout, paint, effects, and unheld images complete before returning.

Example (`Screen_mount.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

void example(Screen& host) { host.mount(+[](const int& i) { return txt("", fmt("%d", i)); }, 2); }
```

Mounts a props-taking root component function pointer onto `Screen& host` with integer prop `2`, rendering `txt("", fmt("%d", i))` and flushing the initial frame automatically via `act()`.

```cpp
// Screen member
void mount(Node* (*fn)());
```

Props-free function-pointer overload `void mount(Node* (*fn)())` (accepting an optional `Site` parameter in `IW_DEBUG` builds). Calls `rt.mount(...)` and immediately flushes the initial render, style, layout, paint, and effect pass via `act()`.

Example (`Screen_mount2.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

void example(Screen& host) { host.mount(+[]() { return txt("", "Notes"); }); }
```

Mounts a stateless props-free root component lambda onto `Screen& host`, returning `txt("", "Notes")` and running the full initial render, style, layout, and paint pass automatically via `act()` before returning.

```cpp
// Screen member
template<auto F> void mount(const detail::ComponentProps<F>& props = {});
```

Compile-time function-pointer template overload `template<auto F> void mount(const ComponentProps<F>& props = {})` forwarding to `rt.mount<F>(props)` and running `act()`. Allows omitting `props` for props-free components or default-constructible prop structs (such as `Chip` with `ChipProps` below). Functions returning `LibraryNode` are explicitly deleted at compile time to enforce direct-call syntax.

Example (`Screen_mount3.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

struct ChipProps { Str label; };
static Node* Chip(const ChipProps& p) { return txt("", p.label); }

void example(Screen& host) { host.mount<Chip>({"Ready"}); }
```

Defines a local `ChipProps` struct and `Chip(const ChipProps& p)` component returning `txt("", p.label)`, then mounts it onto `Screen& host` with `host.mount<Chip>({"Ready"})` and flushes the initial frame.

```cpp
// Screen member
template<auto F> void mount(const LibraryComponent<F>&, const detail::ComponentProps<F>& props = {});
```

Library-component overload `template<auto F> void mount(const LibraryComponent<F>&, const ComponentProps<F>& props = {})` allowing library component objects (such as `DatePicker`) to be mounted directly on a `Screen` with designated-initializer props, followed immediately by `act()`.

Example (`Screen_mount4.inc`):

```cpp
#include "ui/testing.h"
#include "ui/components/date_picker.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;
using namespace iw::ui::testing;

void example(Screen& host) { host.mount(DatePicker, {.placeholder = "Choose a due date"}); }
```

Mounts the `DatePicker` library component directly onto `Screen& host` with `{.placeholder = "Choose a due date"}` and runs the initial frame so queries can inspect the mounted control immediately.

```cpp
// Screen member (IW_DEBUG builds)
bool expect_rendered(Slice<const Str> names) const;
```

`IW_DEBUG`-only assertion checking that `ui.render_log()` matches the exact component render attempt sequence in `names` (including repeats and length). Each expected name matches either the full qualified component name or its short unqualified name (the suffix after the last outer `::` outside template angle brackets, such as `"Page"` or `"Counter"`). Calls `fail(...)` on the first mismatch and returns `false`, or returns `true` when every entry matches.

Example (`Screen_expect_rendered.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

#if IW_DEBUG
bool example(const Screen& screen) {
  static const Str order[] = {"Page", "Counter"};
  return screen.expect_rendered(Slice<const Str>{order, 2});
}
#endif
```

Under `#if IW_DEBUG`, passes a `Slice<const Str>` containing `{"Page", "Counter"}` to `screen.expect_rendered(...)` to assert the exact ordered sequence of component render attempts currently recorded in `ui.render_log()`.

```cpp
// Screen member (IW_DEBUG builds)
template<usize N> bool expect_rendered(const Str (&names)[N]) const;
```

`IW_DEBUG`-only fixed-array convenience overload `template<usize N> bool expect_rendered(const Str (&names)[N]) const` forwarding a braced string-literal array directly to `expect_rendered(Slice<const Str>)` without manually constructing a `Slice`.

Example (`Screen_expect_rendered2.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

#if IW_DEBUG
bool example(const Screen& screen) { return screen.expect_rendered({"Counter"}); }
#endif
```

Under `#if IW_DEBUG`, calls `screen.expect_rendered({"Counter"})` using the fixed-array convenience overload to verify that only `"Counter"` attempted a render in `ui.render_log()` since the log was last cleared.

```cpp
// Screen member
void act();
```

Drives `rt.frame(canvas)` repeatedly (up to `100` iterations) until `!rt.pending()`. When nothing is pending and `!hold_images && images_busy(&doc)`, calls `images_wait(&doc)` to finish in-flight image loads and decodes and continues running any frames those results request. If work is still pending after `100` frames, reports an infinite render/effect loop error (including dirty component names in `IW_DEBUG` builds). Every event helper on `Screen` ends with `act()`.

Example (`Screen_act.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self) {
  return self.act();
}
```

Calls `self.act()` on a `Screen&` to flush pending renders, effects, style resolution, layout, paint, and unheld image decodes until the runtime settles with no immediate work left.

```cpp
// Screen member
void load_images();
```

Temporarily clears `hold_images`, calls `act()` so every image load and decode started so far (plus follow-up decodes their results trigger) finishes and runs its frames, then restores the previous `hold_images` flag. Use together with `hold_images = true` to assert on loading states before releasing images.

Example (`Screen_load_images.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self) {
  return self.load_images();
}
```

Calls `self.load_images()` on a `Screen&` after inspecting a held loading state to wait for queued image loads and decodes and run the frames that display the decoded images.

```cpp
// Screen member
void advance(f64 ms);
```

Advances the fake `clock` forward by `ms` milliseconds (`(u64)(ms * 1e6 + 0.5)` ns, saturating at `~0ull`). Returns immediately as a no-op when `!(ms > 0)`. While `rt.wake_at()` falls in `(0, target]` (capped at `100000` wakes), advances `clock` to each due wake in chronological order (timers, 60 Hz animation frames when `ScreenOptions::animate` is `true`, caret blinks, drag auto-scroll, overlay scrollbar fade, idle trims), calling `act()` and running `rt.frame(canvas)` if `rt.stats.at != clock` and `!rt.trim_idle(canvas)`. Finally sets `clock = target`, runs `act()`, and executes a final `rt.frame(canvas)` if an animation wake is active and `rt.stats.at != clock`.

Example (`Screen_advance.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self) {
  return self.advance(1.0);
}
```

Calls `self.advance(1.0)` on a `Screen&` to move the fake clock forward by `1.0` ms, executing every scheduled timer, animation frame, blink, or trim wake due within that interval.

```cpp
// Screen member
void resize(V2 viewport, f32 scale = 1);
```

Resizes the runtime viewport to `viewport` logical px at device scale `scale` (default `1`). If `canvas` (`ScreenOptions::pixels`) is active, also resizes the CPU rasterizer to `ceilf(viewport * scale)` and calls `rt.repaint()` because a resized canvas starts blank (existing textures survive). Ends with `act()`.

Example (`Screen_resize.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, V2 viewport) {
  return self.resize(viewport);
}
```

Calls `self.resize(viewport)` on a `Screen&` to apply a new logical window size at default scale `1`, trigger responsive layout and style updates, and flush the resulting frame.

```cpp
// Screen member
void system_theme(const platform::SystemTheme& theme);
```

Delivers a `platform::SystemTheme` change (simulating `EventKind::SystemTheme` from the operating system: dark appearance and reduced-motion preference) to `rt.set_system_theme(theme)` and flushes resulting restyles and `use_theme` updates via `act()`.

Example (`Screen_system_theme.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, const platform::SystemTheme& theme) {
  return self.system_theme(theme);
}
```

Calls `self.system_theme(theme)` on a `Screen&` to simulate an operating system light/dark or reduced-motion change and flush managed theme classes, `MediaPrefs`, and `use_theme` subscribers immediately via `act()`.

```cpp
// Screen member
void window_frame(const platform::WindowFrame& f);
```

Delivers a `platform::WindowFrame` state update (maximized, fullscreen, active, inset metrics, simulating `EventKind::WindowState`) to `rt.set_window_frame(f)`. Calls `act()` if `doc.root` is already mounted; when called before `mount()`, the state takes effect on the first mounted frame.

Example (`Screen_window_frame.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, const platform::WindowFrame& f) {
  return self.window_frame(f);
}
```

Calls `self.window_frame(f)` on a `Screen&` to simulate a native window state change (such as maximizing or deactivating the window) and update `use_window_frame` subscribers such as `TitleBar`.

```cpp
// Screen member
platform::HitArea hit_area(V2 p) const;
```

Queries `platform::hit_area_at(hit_regions.slice(), p)` against the regions most recently reported via `Runtime::on_hit_regions`, returning the `platform::HitArea` of the last region containing logical point `p` (or `HitArea::Client` when none contains `p`).

Example (`Screen_hit_area.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(const Screen& self, V2 p) {
  return self.hit_area(p);
}
```

Calls `self.hit_area(p)` on a `const Screen&` to verify what non-client window region (`Caption`, `Minimize`, `Maximize`, `Close`, `Client`, etc.) the platform hit-test reports at logical point `p`.

```cpp
// Screen member
Queries within(Element* el);
```

Returns a `Queries` handle bound to `this` and scoped to subtree `el`, so queries search only inside `el` (for example a specific dialog or table row). Calls `fail("within: no element")` if `el` is `nullptr`.

Example (`Screen_within.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, Element* el) {
  return self.within(el);
}
```

Calls `self.within(el)` on a `Screen&` to construct a scoped `Queries` view restricted to `el`'s subtree so subsequent `get_by_*` or `query_by_*` lookups ignore sibling elements outside `el`.

```cpp
// Screen member
void click(Element* el);
```

Clicks the center of `el`'s visible clipped border box with the primary mouse button (`MouseMove`, `MouseDown(Left, clicks=1)`, `MouseUp(Left)`), flushing `act()` after each event. If `el` is initially scrolled out of view, attempts `scroll_into_view(el)` once before failing. Reports an error via `fail(...)` and sends no events when `el` is `nullptr`, has no visible box, or is covered by another element at its visible center.

Example (`Screen_click.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, Element* el) {
  return self.click(el);
}
```

Calls `self.click(el)` on a `Screen&` to perform a hit-tested primary mouse click at the visible center of `el`, failing automatically if `el` is null, clipped off-screen, or occluded.

```cpp
// Screen member
void double_click(Element* el);
```

Performs a hit-tested primary double click at the visible center of `el`: first a full primary click (`clicks = 1`), then `MouseDown(Left, clicks = 2)` and `MouseUp(Left)`, each flushed via `act()`. Uses the same visibility, scroll-into-view, and occlusion checks as `click`.

Example (`Screen_double_click.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, Element* el) {
  return self.double_click(el);
}
```

Calls `self.double_click(el)` on a `Screen&` to deliver a hit-tested two-click sequence (`clicks = 1` then `clicks = 2`) at `el`'s visible center, for example selecting a word or activating an item.

```cpp
// Screen member
void triple_click(Element* el);
```

Performs a hit-tested primary triple click at the visible center of `el`: clicks `1`, `2`, and `3` in sequence (`MouseDown`/`MouseUp` pairs at the current fake `clock`), each followed by `act()`. In selectable text or text inputs, triple-clicking selects the line or paragraph.

Example (`Screen_triple_click.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, Element* el) {
  return self.triple_click(el);
}
```

Calls `self.triple_click(el)` on a `Screen&` to deliver a hit-tested three-click sequence (`clicks = 1`, `2`, `3`) at `el`'s visible center, exercising line or paragraph selection in editable or selectable text.

```cpp
// Screen member
void press(Element* el, platform::MouseButton button);
```

Performs a hit-tested single press and release of an arbitrary `platform::MouseButton` (`Middle`, `Right`, `X1`, `X2`, or `Left`) at the visible center of `el`, with the same visibility and occlusion checks as `click`, ending with `act()`.

Example (`Screen_press.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, Element* el, platform::MouseButton button) {
  return self.press(el, button);
}
```

Calls `self.press(el, button)` on a `Screen&` to send a hit-tested press and release of `button` (such as `MouseButton::Right` to open a context menu) at `el`'s visible center.

```cpp
// Screen member
void hover(Element* el);
```

Moves the mouse pointer to the visible center of `el` (with the same visibility, scroll-into-view, and occlusion checks as `click`), updating hover state (`StateHover`), tooltips, and pointer enter/over handlers, then runs `act()`.

Example (`Screen_hover.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, Element* el) {
  return self.hover(el);
}
```

Calls `self.hover(el)` on a `Screen&` to move the pointer onto `el`'s visible center, updating `:hover` styles, tooltips, and pointer-enter handlers and flushing resulting frames via `act()`.

```cpp
// Screen member
void unhover();
```

Sends `platform::EventKind::MouseLeave` (stamped with `clock`) to the runtime and flushes `act()`, clearing hover state and firing pointer-leave callbacks across the hovered chain as when the cursor exits the window.

Example (`Screen_unhover.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self) {
  return self.unhover();
}
```

Calls `self.unhover()` on a `Screen&` to simulate the pointer leaving the host window, clearing active hover state, firing pointer-leave listeners, and closing hover-triggered tooltips or highlights.

```cpp
// Screen member
void focus(Element* el);
```

Programmatically focuses `el` via `ui::focus(&doc, el, last_input_keyboard(&doc))` (preserving keyboard-focus visibility when the most recent input was from the keyboard) and flushes `act()`. Reports an error via `fail("focus: no element")` when `el` is `nullptr`.

Example (`Screen_focus.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, Element* el) {
  return self.focus(el);
}
```

Calls `self.focus(el)` on a `Screen&` to move keyboard focus directly to `el`, updating focus ring state according to the last input modality and flushing frames via `act()`.

```cpp
// Screen member
void blur();
```

Clears keyboard focus from the currently focused element via `ui::blur(&doc)` (clearing focus states and firing focusout and blur listeners on the previously focused chain) and flushes resulting frames via `act()`.

Example (`Screen_blur.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self) {
  return self.blur();
}
```

Calls `self.blur()` on a `Screen&` to clear focus from the active control, firing blur handlers, committing or closing focus-dependent UI state, and flushing frames via `act()`.

```cpp
// Screen member
void tab(bool shift = false);
```

Sends a `Key::Tab` key press and release (with `platform::ModShift` when `shift` is `true`, default `false`) to advance or reverse focus through the document's tab order, flushing `act()`.

Example (`Screen_tab.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self) {
  return self.tab();
}
```

Calls `self.tab()` on a `Screen&` to send a forward Tab key press, moving focus to the next tabbable control in document order and flushing the resulting focus frame.

```cpp
// Screen member
void key(platform::Key k, u8 mods = 0);
```

Sends `EventKind::KeyDown` and `EventKind::KeyUp` for `k` with modifier bitmask `mods` (default `0`, combining `platform::ModShift`, `ModCtrl`, `ModAlt`, `ModSuper`) to the focused element (or document root when nothing is focused), flushing `act()` after each event.

Example (`Screen_key.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, platform::Key k) {
  return self.key(k);
}
```

Calls `self.key(k)` on a `Screen&` to press and release a `platform::Key` (such as `Key::Enter`, `Key::Escape`, or arrow keys) on the currently focused element with default zero modifiers.

```cpp
// Screen member
void type(Element* el, Str text);
```

Simulates a user typing UTF-8 `text` into `el`: first calls `click(el)`; if `el` is focused and is a `Tag::Input` or `Tag::TextArea`, places the caret at the end of `el->text` (`text_field_select`) and flushes `act()`; then decodes each UTF-8 code point, sending `KeyDown` (mapping ASCII letters with `ModShift` for uppercase, digits, `' '`, `'\n'` to `Key::Enter`, `'\t'` to `Key::Tab`, and other code points to `Key::Unknown`), `act()`, `EventKind::Text` when `!r.prevented && cp >= 0x20 && cp != 0x7F`, and `KeyUp`. Fails if `el` is `nullptr`.

Example (`Screen_type.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, Element* el) {
  return self.type(el, "Notes");
}
```

Calls `self.type(el, "Notes")` on a `Screen&` to click `el`, move the caret to the end of its existing value when it is a text control, and deliver per-character key and text events for `"Notes"`.

```cpp
// Screen member
void pointer_move(V2 pos);
```

Sends a raw `EventKind::MouseMove` at window-space logical coordinate `pos` (stamped with `clock`) without element visibility or occlusion checks, letting hit testing resolve whichever element sits at `pos`, then flushes `act()`.

Example (`Screen_pointer_move.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, V2 pos) {
  return self.pointer_move(pos);
}
```

Calls `self.pointer_move(pos)` on a `Screen&` to move the mouse pointer directly to logical window coordinate `pos` without element-based visibility, scroll-into-view, or occlusion assertions, flushing `act()` afterward.

```cpp
// Screen member
void click_at(V2 pos);
```

Performs a primary mouse click at raw logical window coordinate `pos` (`pointer_move(pos)`, `MouseDown(Left, clicks=1)`, `MouseUp(Left)`), flushing `act()` after each event. Useful for clicking outside overlays (backdrop dismiss) or at explicit coordinates.

Example (`Screen_click_at.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, V2 pos) {
  return self.click_at(pos);
}
```

Calls `self.click_at(pos)` on a `Screen&` to click directly at logical window coordinate `pos` regardless of which element occupies that point, such as clicking a backdrop to dismiss a popover.

```cpp
// Screen member
void pointer_down(V2 pos, platform::MouseButton button = platform::MouseButton::Left);
```

Moves the pointer to `pos` and sends `EventKind::MouseDown` (`clicks = 1`) for `button` (default `MouseButton::Left`), flushing `act()`. Pair with `pointer_move` and `pointer_up` for custom multi-step interactions.

Example (`Screen_pointer_down.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, V2 pos) {
  return self.pointer_down(pos);
}
```

Calls `self.pointer_down(pos)` on a `Screen&` to move the pointer to logical coordinate `pos` and press the primary mouse button without releasing it yet, ready for custom drag steps.

```cpp
// Screen member
void pointer_up(V2 pos, platform::MouseButton button = platform::MouseButton::Left);
```

Moves the pointer to logical coordinate `pos` via `pointer_move(pos)` and sends `EventKind::MouseUp` for `button` (default `MouseButton::Left`, stamped with `clock`), flushing `act()` after each event to finish a press or drag.

Example (`Screen_pointer_up.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, V2 pos) {
  return self.pointer_up(pos);
}
```

Calls `self.pointer_up(pos)` on a `Screen&` to move the pointer to logical coordinate `pos` and release the primary mouse button, completing an in-progress press or drag interaction cleanly.

```cpp
// Screen member
void drag(Element* el, V2 by, u32 steps = 10, f64 ms = 160);
```

Performs a hit-tested primary mouse drag starting at `el`'s visible center and moving by offset `by` logical px across `steps` evenly spaced moves (default `10`; `0` is clamped to `1`) spread over `ms` milliseconds of fake time (default `160`), delegating to `drag_at`. Reports an error if `el` is null, off-screen, or covered.

Example (`Screen_drag.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, Element* el, V2 by) {
  return self.drag(el, by);
}
```

Calls `self.drag(el, by)` on a `Screen&` to press at `el`'s visible center, interpolate pointer moves by `by` logical px over `10` steps (`160` ms of fake clock), and release.

```cpp
// Screen member
void drag_at(V2 from, V2 by, u32 steps = 10, f64 ms = 160);
```

Presses the primary mouse button at logical coordinate `from`, runs `steps` (minimum `1`) iterations of `advance(ms / steps)` followed by `pointer_move` along the linear segment to `from + by`, and sends `MouseUp(Left)` at `from + by` right after the last move. Stepping `advance` between moves lets gesture thresholds, velocity trackers, and animations observe realistic timestamps.

Example (`Screen_drag_at.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, V2 from, V2 by) {
  return self.drag_at(from, by);
}
```

Calls `self.drag_at(from, by)` on a `Screen&` to execute a timed pointer drag from logical coordinate `from` to `from + by` across `10` stepped moves over `160` ms.

```cpp
// Screen member
void wheel(Element* el, V2 notches);
```

Sends `EventKind::Wheel` with `wheel = notches` at the visible center of `el` (with the same visibility and occlusion checks as `click`), flushing `act()`. Per `platform::Event::wheel`, positive `y` rotates away from the user and scrolls up; negative `y` scrolls down.

Example (`Screen_wheel.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, Element* el, V2 notches) {
  return self.wheel(el, notches);
}
```

Calls `self.wheel(el, notches)` on a `Screen&` to deliver mouse wheel notch deltas at `el`'s visible center, exercising scroll containers, zoomable views, or custom wheel-aware controls and flushing `act()`.

```cpp
// Screen member
void touch_down(u32 id, V2 pos);
  void touch_move(u32 id, V2 pos);
  void touch_up(u32 id, V2 pos);
  void touch_cancel(u32 id, V2 pos);
  void pointer_input(platform::EventKind kind, V2 pos, const platform::PointerInfo& pointer, platform::MouseButton button = platform::MouseButton::Left);
  void dispatch(Event& e);
```

Grouped pointer-input and event-dispatch members on `Screen`: multi-touch contact simulation (`touch_down`, `touch_move`, `touch_up`, `touch_cancel`), generic pointer injection (`pointer_input` for pen/touch/mouse with pressure and tilt), and raw `dispatch(Event&)` through capture and bubble phases. `dispatch(Event& e)` calls `ui::dispatch(&doc, e)` directly without running default actions or `act()`.

Example (`Screen_dispatch.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, Event& e) {
  return self.dispatch(e);
}
```

Calls `self.dispatch(e)` on a `Screen&` to run a synthetic `Event` through capture and bubble listeners on `e.target` without invoking default platform actions or an automatic `act()`.

```cpp
// Screen member
bool select_text(Element* el, u32 from, u32 to);
```

Selects UTF-8 byte range `[from, to)` of `text_content(el)` within selectable static text (`UserSelect::Text` or `UserSelect::All`), damaging changed lines and flushing `act()`. Supports backward selection (`from > to`) and collapsed ranges inside a selectable region. Calls `fail(...)` and returns `false` when `el` is `nullptr`, either byte offset is out of range, or the range does not lie inside one selectable region.

Example (`Screen_select_text.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

bool example(Screen& self) {
  // Bytes [6, 11) of the text: "world".
  return self.select_text(self.get_by_text("Hello world"), 6, 11);
}
```

Finds the `"Hello world"` element and calls `self.select_text(..., 6, 11)` to select the UTF-8 byte range `[6, 11)` (`"world"`) in selectable static text, returning `true` when selection succeeds.

```cpp
// Screen member
String selected_text() const;
```

Returns the currently selected static text across `doc` as an owned `String`, matching what `Ctrl+C` copies (plain text with `UserSelect::None` spans omitted, or empty when nothing is selected).

Example (`Screen_selected_text.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

bool example(Screen& self) {
  self.select_text(self.get_by_text("Hello world"), 0, 5);
  return self.selected_text().str() == "Hello";
}
```

Selects UTF-8 bytes `[0, 5)` of the `"Hello world"` element via `select_text` and verifies that `self.selected_text().str() == "Hello"` matches the plain-text selection as `Ctrl+C` would copy it.

```cpp
// Screen member
Rect box(const Element* el) const;
```

Returns `el`'s laid-out border box in window logical pixels (`element_box(el, &doc).border`) with ancestor scroll offsets and CSS transforms/translations applied. Returns an empty `Rect` for `nullptr` or an element without layout.

Example (`Screen_box.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(const Screen& self, const Element* el) {
  return self.box(el);
}
```

Calls `self.box(el)` on a `const Screen&` to retrieve `el`'s window-space border `Rect` in logical pixels after layout, scroll offsets, and CSS transforms have been applied.

```cpp
// Screen member
bool expect_text_centered(Element* el, f32 tolerance = 2);
```

Verifies that the vertical midpoint of `el`'s visible in-flow text label falls within `tolerance` logical px (default `2`) of `el`'s content-box vertical midpoint. Measures cap-height-to-baseline when the font face exposes `cap_height > 0` (otherwise line-box bounds), handling nested text elements and single-line `Tag::Input` controls while skipping hidden, zero-opacity, and absolutely/fixed-positioned children. Calls `fail(...)` and returns `false` on invalid arguments, missing laid-out text (such as icon-only buttons), or centering error exceeding `tolerance`.

Example (`Screen_expect_text_centered.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, Element* el) {
  return self.expect_text_centered(el);
}
```

Calls `self.expect_text_centered(el)` on a `Screen&` to assert that a button, badge, or single-line input label is vertically centered within its content box inside the default `2` logical px tolerance.

```cpp
// Screen member
Color pixel(i32 x, i32 y);
```

Reads device pixel `(x, y)` from the CPU software rasterizer (`ScreenOptions::pixels = true`) as a `Color{r, g, b, a}`. Calls `fail(...)` and returns `{}` when `canvas` is null, and returns `{}` silently for out-of-bounds coordinates. Caches one `canvas->read_pixels` readback per rendered frame (`rt.stats.frame`) so inspecting many pixels in one frame stays fast.

Example (`Screen_pixel.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self) {
  return self.pixel(1, 1);
}
```

Calls `self.pixel(1, 1)` on a `Screen&` constructed with `ScreenOptions{.pixels = true}` to read the rendered RGBA `Color` at device pixel `(1, 1)` from the latest frame.

```cpp
// Screen member
String debug(const Element* el = nullptr) const;
```

Serializes `el`'s subtree (or all direct children of `doc.root` when `el == nullptr`) into deterministic indented markup showing tags, `class="..."`, attributes, `value="..."` for non-empty `Input`/`TextArea` controls, `icon=N` for `Tag::Icon`, and quoted escaped text nodes. Suitable for failure diagnostics and tree snapshot assertions.

Example (`Screen_debug.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(const Screen& self) {
  return self.debug();
}
```

Calls `self.debug()` on a `const Screen&` to serialize the mounted document's element tree as stable, deterministic indented markup for snapshot assertions or test failure diagnostics.

```cpp
// Screen member
void fail(const char* format, ...) const IW_PRINTF(2, 3);
```

Formats a `printf`-style error message into `last_error`, increments `errors`, and forwards `last_error.c_str()` to `on_error` when installed (otherwise logs via `log_info`). Used internally by failed queries, invalid events, and teardown unknown-class checks, and available for custom test assertions.

Example (`Screen_fail.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

void example(Screen& screen, int count) { if (count < 0) screen.fail("Negative count: %d", count); }
```

Calls `screen.fail("Negative count: %d", count)` when a custom invariant check fails, formatting the message into `last_error`, incrementing `errors`, and forwarding it to `screen.on_error` when installed.

```cpp
// Screen member
void touch_down(u32 id, V2 pos);
```

Starts a touch contact with non-zero contact `id` (`0` is reserved for mouse) at logical window coordinate `pos` (`PointerType::Touch`, `pressure = 0.5f`), flushing `act()`. Multiple distinct IDs held down simultaneously form a multi-touch gesture.

```cpp
// Screen member
void touch_move(u32 id, V2 pos);
```

Moves an active touch contact `id` to logical window coordinate `pos` with `PointerType::Touch` and `pressure = 0.5f`, dispatching pointer move events through `pointer_input` and flushing `act()`.

```cpp
// Screen member
void touch_up(u32 id, V2 pos);
```

Releases touch contact `id` at logical coordinate `pos` (`EventKind::MouseUp` followed by `EventKind::MouseLeave` for that contact, matching lifted touch behavior where hover does not linger), flushing `act()` after each event.

```cpp
// Screen member
void touch_cancel(u32 id, V2 pos);
```

Cancels an active touch contact `id` at logical coordinate `pos` by sending `EventKind::MouseCancel` followed by `EventKind::MouseLeave` for that contact (simulating OS gesture preemption), flushing `act()` after each event.

Example (`contacts.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;

void example(testing::Screen& screen) {
  screen.touch_down(1, {12, 14});
  screen.touch_move(1, {12, 20});
  screen.touch_down(2, {24, 20});
  screen.touch_cancel(2, {24, 20});
  screen.touch_up(1, {12, 20});
}
```

Drives a two-finger touch interaction on `testing::Screen& screen`: starts contact `1`, drags it downward, adds a second contact `2`, cancels contact `2`, and lifts contact `1`.

```cpp
// Screen member
void pointer_input(platform::EventKind kind, V2 pos, const platform::PointerInfo& pointer, platform::MouseButton button = platform::MouseButton::Left);
```

Dispatches an arbitrary `platform::EventKind` at logical coordinate `pos` with a caller-supplied `platform::PointerInfo` (for example `PointerType::Pen` with custom `id`, `pressure`, and tilt, or custom touch metadata) and optional `button` (default `MouseButton::Left`, populated on `MouseDown`/`MouseUp` with `clicks = 1` on `MouseDown`), flushing `act()`.

Example (`pen.inc`):

```cpp
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;

void example(testing::Screen& screen) {
  const platform::PointerInfo pen{.id = 4, .type = platform::PointerType::Pen, .pressure = 0.6f};
  screen.pointer_input(platform::EventKind::MouseDown, {30, 20}, pen);
  screen.pointer_input(platform::EventKind::MouseUp, {30, 20}, pen);
}
```

Constructs a `platform::PointerInfo` for a stylus (`id = 4`, `PointerType::Pen`, `pressure = 0.6f`) and dispatches `MouseDown` followed by `MouseUp` at logical coordinate `{30, 20}` via `screen.pointer_input`.
