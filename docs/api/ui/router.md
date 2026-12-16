# `ui/router.h`

Declarative client-side routing for desktop UI trees: nested layouts with outlets, typed `:param` and `*` splat routes, in-memory history with scroll restoration, synchronous and asynchronous route loaders with pending/error boundaries and cancellation, navigation blockers, `keep_alive` route caching, and animated page transitions.

`ui/router.h` compiles a static table of `Route` constants once into a segment trie and drives UI updates on the UI thread with pooled snapshots, matches, and loader storage so steady-state navigation allocates no heap memory beyond what route loaders and pages allocate themselves.

- **Route table and matching (`Route`, `RouteOf`, `route`, `Router`)**: declare parent routes before their children with paths relative to their parent (up to `32` nesting levels and `64` path segments). Matching is case-sensitive on whole segments (ignoring empty/trailing slashes): at each segment static beats `:param`, which beats `*` splat with backtracking; at path end `index` beats non-index routes, which beat `*` splat. Pathless non-index routes act as layout wrappers around children.
- **Rendering, caching, and transitions (`RouterProvider`, `Outlet`, `OutletProps`, `Link`, `use_link`, `link_anchor`)**: each `Outlet` renders its level's matched page inside a `<div data-slot="route" data-state="open"|"closed">` wrapper (`"contents"` by default). Layouts above the changed level preserve state without rerendering; `keep_alive` keeps inactive pages mounted with `hidden` and `inert` (freezing their hook views and reusing cached loader data on the same path); `OutletProps::transitions` uses `use_presence` (`ui/anim.h`) so leaving pages stay mounted and `inert` until exit animations finish.
- **History and scroll restoration (`Router::go`, `back`, `forward`, `use_scroll_restoration`)**: in-memory ring of up to `RouterOptions::max_history` entries (paths up to `64` bytes stored inline), window-level `Alt+Left` / `Alt+Right` and mouse `X1` / `X2` back/forward handling (suppressed in editable targets or under modal layers), and per-entry scroll offset restoration for up to `4` showing scroll containers.
- **Loaders and blockers (`LoaderFn`, `Load`, `Router::revalidate`, `use_loader_data`, `use_blocker`, `use_blocker_if`)**: loaders run on newly matched routes and resolve synchronously or later on the UI thread, supporting `pending` fallbacks (`pending_ms`), nearest-ancestor error boundaries (`use_route_error`), cancellation (`Load::on_cancel`), redirects (`Load::redirect`), and unsaved-change blockers on showing pages.

Public signatures and examples share `u8`, `u32`, `u64`, `i32`, `f32`, `usize` (`base/core.h`), `Str`, `String` (`base/str.h`), `Slice` (`base/array.h`), `Fn` (`base/fn.h`), `V2` (`base/math.h`), `Element`, `Tag`, `Document`, `Event`, `EventType` (`ui/dom.h`), `use_presence` (`ui/anim.h`), and `Node`, `Ref`, `Site` (`ui/tree.h`), including builder and hook calls `div`, `el`, `txt`, and `use_effect`.

```cpp
using PageFn = Node* (*)();
```

Function pointer type `Node* (*)()` for route page, layout, pending-fallback, error-boundary, and not-found components. A layout `PageFn` renders an `Outlet()` where its matched child route appears; when `Route::component` is `nullptr`, the router renders a default `Outlet()` automatically.

Example (`type_PageFn.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

Node* notes_page();
constexpr PageFn notes = notes_page;
```

Declares a `notes_page()` function and binds a `constexpr PageFn` pointer to it, showing the plain non-capturing function-pointer signature accepted by `Route::component`, `Route::pending`, `Route::error`, and `RouterOptions::not_found` inside a static route table.

```cpp
using LoaderFn = void (*)(const LoaderArgs& args, Load load);
```

Function pointer type `void (*)(const LoaderArgs& args, Load load)` that loads data for a route match before it is displayed. Complete `load` either synchronously during the call (so the navigation commits immediately) or later on the UI thread (for example after a worker posts results back), via `resolve`, `reject`, or `redirect`.

Example (`type_LoaderFn.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

constexpr LoaderFn count = +[](const LoaderArgs&, Load result) { result.resolve(7); };
```

Defines a `constexpr LoaderFn` lambda that ignores `LoaderArgs` and immediately resolves `Load` synchronously with the integer `7`, illustrating the non-capturing function-pointer signature expected by `Route::loader` for synchronous or asynchronous route loading.

```cpp
struct Route {
  const Route* parent = nullptr;
  Str path;
  bool index = false;
  PageFn component = nullptr;
  LoaderFn loader = nullptr;
  PageFn pending = nullptr;
  f32 pending_ms = 0;
  PageFn error = nullptr;
  bool keep_alive = false;
  bool remount_on_params = false;
  Str title;
  const void* handle = nullptr;
};
```

Declarative descriptor for one node in a route table. Declare `Route` objects as `const` or `constexpr` globals (pointer address is route identity) and list parents before children in the table passed to `Router`:

- `parent` (`nullptr`): parent `const Route*`, or `nullptr` for a top-level route.
- `path`: path pattern relative to `parent` (top-level routes may start with `"/"`; child paths starting with `"/"` are invalid and skipped during table compilation). Segments are static (`"docs"`), parameter (`":id"`, non-empty name), or trailing splat (`"*"`, last segment only, matches zero or more remaining segments). Empty `path` with `index == false` defines a pathless layout that cannot end a match alone.
- `index` (`false`): matches the parent's path exactly; cannot have children, and any non-empty `path` is logged and ignored.
- `component` (`nullptr`): `PageFn` rendered at this level (`nullptr` renders `Outlet()`).
- `loader` (`nullptr`): `LoaderFn` run when this route matches a new path or parent.
- `pending` (`nullptr`) and `pending_ms` (`0`): fallback `PageFn` shown after the smallest `pending_ms` across pending levels when every pending level has a `pending` component and none would unmount an already-mounted page (same route with new params, or a `keep_alive` route that already rendered).
- `error` (`nullptr`): error boundary `PageFn` replacing this level when its own or a descendant's loader fails (`use_route_error` reports the failure).
- `keep_alive` (`false`): keeps the page mounted with `hidden` and `inert` when inactive, freezing its hook views and reusing cached loader data on the same path. Takes precedence over `remount_on_params`.
- `remount_on_params` (`false`): keys the page instance by its matched pathname so parameter changes mount a fresh component instance instead of rerendering the existing one (ignored when `keep_alive` is `true`).
- `title` and `handle` (`nullptr`): metadata exposed via `RouteMatch::route` and `use_matches` for breadcrumbs, titles, and app-defined route handles.

Example (`type_Route.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

auto example(const Route& r) {
  return href(r);
}
```

Calls `href(r)` on a parameter-free `const Route&` inside a component to expand the route's full ancestor-to-leaf absolute path into the active render region for use in `LinkProps::to` or anchor `href` attributes.

```cpp
template<typename P> struct RouteOf : Route {};
```

Zero-overhead typed subclass `template<typename P> struct RouteOf : Route {}` pairing a `Route` with a compile-time parameter struct `P`. Constructed with `route<P>(r)` and accepted by typed overloads of `Router::navigate`, `Navigator::operator()`, `href`, and `use_params`.

```cpp
template<typename P> consteval RouteOf<P> route(const Route& r);
```

`consteval` factory `route<P>(const Route& r)` returning `RouteOf<P>`. Verifies at compile time that `P` is a trivially copyable struct composed solely of `Str` fields (`sizeof(P) >= sizeof(Str)`, `sizeof(P) % sizeof(Str) == 0`, `alignof(P) == alignof(Str)`) and that its field count exactly matches the number of `:param` and `*` splat segments across `r` and all of its ancestors in path order.

Example (`type_RouteOf.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

struct NoteParams { Str id; };
constexpr RouteOf<NoteParams> note = route<NoteParams>({.path = "/notes/:id"});
```

Defines a `NoteParams { Str id; }` struct and constructs a compile-time checked `RouteOf<NoteParams>` for `"/notes/:id"` using `route<NoteParams>(...)`, guaranteeing at compile time that the parameter struct's `Str` field count matches the route's `:param` and `*` splat segments.

```cpp
struct RouteParam {
  Str name;
  Str value;
};
```

Single matched path parameter entry in `Params::list`:

- `name`: parameter name without its leading `':'`, or `"*"` for a splat segment.
- `value`: matched path segment view (for `"*"`, the remaining path including internal `'/'` separators, or empty if nothing followed the splat). Views remain valid for the lifetime of the owning `RouteMatch` (or until the next `Router::match` call).

Example (`type_RouteParam.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

auto example(const RouteParam& value) { return value.name; }
```

Reads `value.name` from a `const RouteParam&` to inspect the parameter identifier (stored without a leading colon, or `"*"` for a trailing splat segment) produced while matching a path against a compiled route pattern.

```cpp
struct Params {
  Slice<const RouteParam> list;
  Str get(Str name) const;
  Str operator[](Str name) const;
  u32 size() const;
  template<typename P> P as() const;
};
```

Read-only view over a match's cumulative `RouteParam` list (`Slice<const RouteParam> list`, ordered from root ancestor down to the route itself):

- `get(Str name)` / `operator[](Str name)`: linear lookup returning the first matching parameter value, or an empty `Str` when absent.
- `size()`: returns `static_cast<u32>(list.len)`.
- `as<P>()`: unpacks parameter values in path order into a typed struct `P` of `Str` fields.

Example (`type_Params.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Params& self) {
  return self.size();
}
```

Calls `self.size()` on a `const Params&` to obtain the total number of cumulative `:param` and `*` splat entries captured along the route chain from the root ancestor down to the current route.

```cpp
// Params member
Str get(Str name) const;
```

Searches `list` in path order for a parameter whose `name` equals `name` and returns its `value` view, or an empty `Str` if no parameter with that name exists in the match.

Example (`Params_get.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Params& self) {
  return self.get("notes");
}
```

Calls `self.get("notes")` on a `const Params&` to look up the matched string value for the `"notes"` parameter in path order, receiving an empty `Str` view when that parameter name is absent from the match.

```cpp
// Params member
Str operator[](Str name) const;
```

Subscript shorthand forwarding directly to `get(name)`: performs a linear search over `list` in path order for the first entry matching `name` and returns its `Str` value view, or an empty `Str` when absent.

Example (`Params_operator.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Params& self) {
  return self.operator[]("notes");
}
```

Invokes `self.operator[]("notes")` on a `const Params&` as subscript shorthand for `get("notes")`, scanning cumulative parameters in path order and returning the matched parameter's string view or an empty `Str` when absent.

```cpp
// Params member
u32 size() const;
```

Returns the total number of cumulative `RouteParam` entries captured in `list` from the root route down to this level as a `u32` (equivalent to `static_cast<u32>(list.len)`).

Example: `type_Params.inc`, above.

```cpp
// Params member
template<typename P> P as() const;
```

Unpacks `list` in path order (root ancestors first, including any trailing splat) into a trivially copyable struct `P` of `Str` fields via bit-cast. If `list` has fewer entries than `P` has fields, remaining trailing fields are zero-initialized to empty `Str` views; extra entries beyond `P`'s fields are ignored.

Example (`Params_as.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

struct NoteParams { Str id; };
NoteParams example(Params params) { return params.as<NoteParams>(); }
```

Unpacks a `Params` value into a `NoteParams { Str id; }` struct using `params.as<NoteParams>()`, mapping positional path parameters from root to leaf directly into named `Str` fields without runtime string-key lookups.

```cpp
enum class HistoryAction : u8 {
  Push, Replace, Pop
};
```

`u8` enum recording how a location was entered or how a navigation intends to update the history stack:

- `HistoryAction::Push`: appends a new history entry (dropping any forward entries ahead of the current index; pushing the exact current path automatically downgrades to `Replace`).
- `HistoryAction::Replace`: overwrites the current history entry in place without changing stack length or forward entries.
- `HistoryAction::Pop`: moves to an existing history entry via `go`, `back`, `forward`, `Alt+Left`/`Alt+Right`, or mouse `X1`/`X2` buttons.

Example (`type_HistoryAction.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = HistoryAction::Push;
```

References `HistoryAction::Push` as a `constexpr` enum value identifying a navigation that appends a new entry onto the router's in-memory history stack and clears forward history rather than replacing in place or popping an existing entry.

```cpp
struct Location {
  Str path;
  u64 state = 0;
  u32 key = 0;
  u32 index = 0;
  HistoryAction action = HistoryAction::Push;
};
```

Snapshot of the active history entry returned by `Router::location()` and `use_location()`:

- `path`: normalized absolute path string (for example `"/docs/42"` or `"/"`).
- `state` (`0`): caller-supplied `u64` value from `NavigateOptions::state` (or `RouterOptions::initial_state`).
- `key` (`0`): monotonically assigned unique non-zero `u32` identifier for the entry (preserved across in-place `Router::revalidate()`).
- `index` (`0`): zero-based position of the entry in the active history stack.
- `action` (`HistoryAction::Push`): how this location was reached.

Example (`type_Location.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

auto example(const Location& value) { return value.path; }
```

Reads `value.path` from a `const Location&` to inspect the normalized absolute path string (such as `"/notes/23"` or `"/"`) captured in the router's currently committed or frozen location snapshot.

```cpp
enum class LoadStatus : u8 {
  None, Pending, Done, Failed
};
```

`u8` enum describing the loader lifecycle state of a `RouteMatch`:

- `LoadStatus::None`: the route has no `loader` function.
- `LoadStatus::Pending`: the route's loader is currently running and has not resolved or failed yet.
- `LoadStatus::Done`: the loader completed via `Load::resolve`.
- `LoadStatus::Failed`: the loader failed via `Load::reject` (`RouteMatch::error` holds the message).

Example (`type_LoadStatus.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = LoadStatus::Pending;
```

References `LoadStatus::Pending` as a `constexpr` enum value representing a route match whose asynchronous loader is still running before its resolved data or error message becomes available to the route component.

```cpp
struct RouteMatch {
  const Route* route = nullptr;
  Str pathname;
  Str pathname_base;
  Params params;
  u32 depth = 0;
  LoadStatus status = LoadStatus::None;
  Str error;
  const void* data = nullptr;
  template<typename T> const T* get() const;
};
```

One matched route level within a location's route chain (accessible through `Router::matches()`, `use_route()`, and `use_matches()`). String and slice views stay valid while the snapshot is shown or frozen inside a `keep_alive` or exiting outlet slot:

- `route`: pointer to the compiled `const Route` in the route table.
- `pathname`: normalized matched path from root through this route, including a splat's remainder.
- `pathname_base`: normalized matched path excluding any `*` splat remainder (`"/"` if the splat is at the root).
- `params`: cumulative `Params` from root down to this level.
- `depth`: zero-based nesting depth in the matched chain.
- `status`: `LoadStatus` for this level's loader.
- `error`: copied error message when `status == LoadStatus::Failed`.
- `data` / `data_type`: type-erased pointer and type tag for the value resolved via `Load::resolve(value)`; read with `get<T>()`.

```cpp
// RouteMatch member
template<typename T> const T* get() const;
```

Returns `const T*` pointing to the value passed to `Load::resolve(T)` if its stored runtime type tag matches `T`, or `nullptr` if the match has no value, resolved with void `resolve()`, is still pending/failed, or holds a different type.

Example (`type_RouteMatch.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

const int* example(const RouteMatch& match) { return match.get<int>(); }
```

Calls `match.get<int>()` on a `const RouteMatch&` to safely retrieve a typed `const int*` pointer to the route's resolved loader payload, returning `nullptr` when the load has no value, is still pending, or resolved to another type.

```cpp
struct LoaderArgs {
  Router* router;
  const Route* route;
  Params params;
  Str path;
  u64 state;
};
```

Read-only context passed by const reference to `LoaderFn`:

- `router`: owning `Router*`.
- `route`: `const Route*` whose loader is running.
- `params`: cumulative `Params` for this route level (views are valid during the synchronous `LoaderFn` call; copy any strings needed by background workers).
- `path`: full normalized target path being loaded.
- `state`: `NavigateOptions::state` of the navigation request.

Example (`type_LoaderArgs.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

auto example(const LoaderArgs& value) { return value.router; }
```

Reads `value.router` from a `const LoaderArgs&` inside a `LoaderFn` callback to access the owning `Router*` alongside the route's matched parameters, normalized target path, and navigation state value.

```cpp
struct Load {
  bool active() const;
  template<typename T> void resolve(T value) const;
  void resolve() const;
  void reject(Str message) const;
  void redirect(Str to) const;
  void on_cancel(Fn<void()> fn) const;
};
```

Trivially copyable handle (`router`, `index`, `gen`) given to `LoaderFn` to complete a route load on the UI thread. Safe to copy into callbacks or pass through a worker queue back to the UI thread; completing a load that was cancelled, superseded, redirected, or already completed is a no-op.

- Loader values resolved via `resolve(T)` are stored in pooled power-of-two blocks up to `4096` bytes (larger values heap-allocate) and require `alignof(T) <= 16` (values requiring alignment greater than `16` bytes are logged and dropped).
- Destructors for non-trivial `T` run automatically when the match is released or replaced.

Example (`type_Load.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

void example(Load result) { result.resolve(7); }
```

Calls `result.resolve(7)` on a `Load` handle to move an integer payload into the match's owned storage, record its runtime type tag, and mark the route's loader status as `LoadStatus::Done`.

```cpp
// Load member
bool active() const;
```

Returns `true` if this `Load` handle still refers to an in-flight load slot (not yet resolved, rejected, redirected, or cancelled by a newer navigation or router destruction), and `false` otherwise (including when `router == nullptr`).

Example (`Load_active.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Load& self) {
  return self.active();
}
```

Calls `self.active()` on a `const Load&` handle on the UI thread to verify whether an asynchronous route load is still in flight and wanted before performing additional work or delivering results.

```cpp
// Load member
template<typename T> void resolve(T value) const;
```

Template member `template<typename T> void resolve(T value) const` that moves `value` into storage owned by the match (subject to `alignof(T) <= 16`), records its type tag and destructor, sets `LoadStatus::Done`, and commits or updates the navigation when all pending levels finish. No-op if the load is no longer active.

Example: `type_Load.inc`, above.

```cpp
// Load member
void resolve() const;
```

Zero-argument overload `void resolve() const` that marks an active load as `LoadStatus::Done` without storing a data value (`RouteMatch::data` remains `nullptr`), allowing side-effect or authorization loaders to unblock navigation.

Example (`Load_resolve2.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Load& self) {
  return self.resolve();
}
```

Calls the zero-argument `self.resolve()` overload on a `const Load&` handle to complete an active route loader that performs authorization checks or preparation without producing a typed data payload for the page.

```cpp
// Load member
void reject(Str message) const;
```

Copies `message` into the match, sets `LoadStatus::Failed`, and activates the nearest ancestor (or own) `Route::error` boundary, falling back to `RouterOptions::error` or the built-in default error view. No-op if the load is no longer active.

Example (`Load_reject.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Load& self) {
  return self.reject("Notes");
}
```

Calls `self.reject("Notes")` on a `const Load&` handle to fail the active route load with a copied error message, instructing the router to render the nearest route or root error boundary instead of the page.

```cpp
// Load member
void redirect(Str to) const;
```

Redirects from an active loader to `to` (resolved with `Relative::Route` relative to the loader's route match) and ends this load immediately:

- **While its navigation is pending**: redirects the pending navigation to `to`, keeping its `HistoryAction` (`Push`, `Replace`, or `Pop` entry slot), preserving `preserve_scroll` unless revalidating, and skipping blockers unless the pending navigation was a `Router::revalidate()` (if a revalidation redirect is blocked, the pending revalidation is abandoned).
- **While its location is already showing with nothing pending**: submits a `HistoryAction::Replace` to `to` subject to active blockers.
- **Stale loads** (kept-alive hidden pages, leaving pages, or locations already being replaced by another navigation): ignored (logged in debug builds).

Example (`Load_redirect.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Load& self) {
  return self.redirect("Notes");
}
```

Calls `self.redirect("Notes")` on a `const Load&` handle to redirect an active route load relative to the loader's matched route, ending the current load and steering the navigation to the new destination.

```cpp
// Load member
void on_cancel(Fn<void()> fn) const;
```

Registers a UI-thread cancellation callback `fn` invoked if this load is cancelled before completing (for example when a newer navigation supersedes it or `Router` is destroyed). Calling `on_cancel` again replaces the previous callback; does nothing if the load is no longer active.

Example (`Load_on_cancel.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Load& self, Fn<void()> fn) {
  return self.on_cancel(fn);
}
```

Calls `self.on_cancel(fn)` on a `const Load&` handle to register a UI-thread cleanup callback that aborts background fetches, cancels timers, or releases pending request handles if a newer navigation supersedes this load.

```cpp
enum class Relative : u8 {
  Route, Path
};
```

`u8` enum selecting how leading `".."` segments in relative paths resolve:

- `Relative::Route` (default): each leading `".."` steps up one ancestor route that contributes a non-empty `path` (plus the depth-0 root; pathless layouts and index routes do not count), then resolves remaining segments below that route's `pathname_base`.
- `Relative::Path`: joins the relative path directly onto the calling match's `pathname`, stepping up one URL path segment per `".."`.

Example (`type_Relative.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = Relative::Route;
```

References `Relative::Route` as a `constexpr` enum value selecting route-hierarchy relative resolution, where each leading `".."` segment ascends one path-bearing ancestor route rather than stepping up one raw slash-separated URL segment.

```cpp
struct NavigateOptions {
  bool replace = false;
  u64 state = 0;
  bool preserve_scroll = false;
  Relative relative = Relative::Route;
};
```

Options passed to `Router::navigate` and `Navigator::operator()`:

- `replace` (`false`): when `true`, replaces the current history entry instead of pushing a new one (pushing the exact current path always replaces regardless).
- `state` (`0`): opaque `u64` stored in `Location::state` for the target history entry.
- `preserve_scroll` (`false`): when `true`, keeps existing scroll offsets on `Push`/`Replace` instead of resetting showing scroll containers to `{0, 0}` (`Pop` always restores saved entry offsets).
- `relative` (`Relative::Route`): controls how relative path strings resolve.

Example (`type_NavigateOptions.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

auto example(const NavigateOptions& value) { return value.replace; }
```

Reads `value.replace` from a `const NavigateOptions&` to check whether a navigation request overwrites the current history entry in place instead of pushing a new entry onto the stack.

```cpp
enum class NavigationState : u8 {
  Idle, Loading
};
```

`u8` enum for `Navigation::state`:

- `NavigationState::Idle`: no pending navigation is waiting on asynchronous loaders.
- `NavigationState::Loading`: a navigation is in flight waiting for one or more route loaders (while the previous location stays visible until loaders complete or `pending_ms` elapses).

Example (`type_NavigationState.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = NavigationState::Idle;
```

References `NavigationState::Idle` as a `constexpr` enum value indicating that no asynchronous route navigation is currently waiting on loaders, useful for toggling global progress bars or toolbar loading indicators.

```cpp
struct Navigation {
  NavigationState state = NavigationState::Idle;
  Str path;
  HistoryAction action = HistoryAction::Push;
};
```

Snapshot of the router's in-flight navigation status returned by `Router::navigation()` and `use_navigation()`:

- `state`: `NavigationState::Idle` or `NavigationState::Loading`.
- `path`: normalized target path when `state == NavigationState::Loading` (empty when `Idle`).
- `action`: `HistoryAction` of the pending navigation when `Loading` (`HistoryAction::Push` default when `Idle`).

Example (`type_Navigation.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

auto example(const Navigation& value) { return value.state; }
```

Reads `value.state` from a `const Navigation&` returned by `Router::navigation()` or `use_navigation()` to determine whether an asynchronous route transition is currently loading (`NavigationState::Loading`) or idle (`NavigationState::Idle`).

```cpp
struct Navigator {
  bool operator==(const Navigator&) const = default;
  void operator()(Str to, const NavigateOptions& o = {}) const;
  void operator()(const Route& r, const NavigateOptions& o = {}) const;
  template<typename P> void operator()(const RouteOf<P>& r, const P& params, const NavigateOptions& o = {}) const;
  void go(i32 delta) const;
  void back() const;
  void forward() const;
};
```

Trivially copyable navigation handle returned by `use_navigate()`, bound to the calling component's route match for relative paths (or the root when called outside routes). Compares by value (`operator==`), so passing a `Navigator` as a `use_effect` dependency reruns the effect only when the route match or router changes.

If a captured `Navigator` outlives its original match (for example after route params change), relative string paths fall back to the route's current match in the shown location (logging once in debug builds); once that route has left the shown location entirely, relative string paths are ignored while absolute paths (`"/..."`), route overloads, and history moves (`go`/`back`/`forward`) continue to work. All methods no-op when `router == nullptr`.

Example (`type_Navigator.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

void example(Navigator nav) { nav("/notes"); }
```

Invokes `nav("/notes")` on a `Navigator` obtained from `use_navigate()` to push the `"/notes"` route programmatically from inside an event handler, command callback, or `use_effect` hook without looking up the router pointer.

```cpp
// Navigator member
bool operator==(const Navigator&) const = default;
```

Defaulted memberwise equality comparing `router`, `from_index`, `from_gen`, and `from_route` by value so a `Navigator` can be passed directly as a stable dependency to `use_effect` or `use_memo` without causing spurious reruns.

Example (`Navigator_operator4.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

// Equal Navigators are equal dependencies: the effect runs again only when signed_in or nav changes.
void example(Navigator nav, bool signed_in) {
  auto to_login = [nav, signed_in] {
    if (!signed_in) nav("/login");
  };
  use_effect(to_login, signed_in, nav);
}
```

Captures `nav` and `signed_in` in a `use_effect` callback that redirects to `"/login"` when signed out, passing `nav` as a value-comparable dependency so the effect only reruns when `nav` or `signed_in` changes.

```cpp
// Navigator member
void operator()(Str to, const NavigateOptions& o = {}) const;
```

Path overload `void operator()(Str to, const NavigateOptions& o = {}) const` that resolves `to` relative to the calling component's route (unless absolute) and navigates with options `o`. Ignores relative paths if the calling route is no longer showing.

Example (`Navigator_operator.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Navigator& self) {
  return self.operator()("Notes");
}
```

Calls `self.operator()("Notes")` on a `const Navigator&` to navigate to the relative child path `"Notes"` beneath the calling component's matched route using default `NavigateOptions` (push history, `Relative::Route`, scroll reset).

```cpp
// Navigator member
void operator()(const Route& r, const NavigateOptions& o = {}) const;
```

Route overload `void operator()(const Route& r, const NavigateOptions& o = {}) const` forwarding directly to `router->navigate(r, o)` to navigate to a parameter-free route's compiled absolute path regardless of current nesting depth.

Example (`Navigator_operator2.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Navigator& self, const Route& r) {
  return self.operator()(r);
}
```

Calls `self.operator()(r)` on a `const Navigator&` with a parameter-free `const Route&`, navigating directly to that route's compiled absolute path regardless of the calling component's current route depth.

```cpp
// Navigator member
template<typename P> void operator()(const RouteOf<P>& r, const P& params, const NavigateOptions& o = {}) const;
```

Typed route overload `template<typename P> void operator()(const RouteOf<P>& r, const P& params, const NavigateOptions& o = {}) const` formatting `r` with `params` at compile-time-checked arity and navigating via `router`.

Example (`Navigator_operator3.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

struct NoteParams { Str id; };
constexpr auto note = route<NoteParams>({.path = "/notes/:id"});
void example(Navigator& nav) { nav(note, {.id = "23"}); }
```

Declares a typed `RouteOf<NoteParams>` for `"/notes/:id"` and calls `nav(note, {.id = "23"})` on a `Navigator&` to format and navigate directly to `"/notes/23"` with compile-time checked parameters.

```cpp
// Navigator member
void go(i32 delta) const;
```

Forwards `delta` to `router->go(delta)` to move through the router's in-memory history stack: negative values step backward, positive values step forward, and `0`, null `router`, or out-of-range targets do nothing.

Example (`Navigator_go.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Navigator& self) {
  return self.go(1);
}
```

Calls `self.go(1)` on a `const Navigator&` to step one entry forward in the router's in-memory history stack (`HistoryAction::Pop`), doing nothing if no forward entry exists or the router pointer is null.

```cpp
// Navigator member
void back() const;
```

Inline shorthand for `go(-1)`: steps one entry backward in the router's in-memory history stack (`HistoryAction::Pop`) when `router` is non-null and a prior entry exists, otherwise does nothing.

Example (`Navigator_back.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Navigator& self) {
  return self.back();
}
```

Calls `self.back()` on a `const Navigator&` to navigate one step backward in the router's in-memory history stack (`HistoryAction::Pop`), equivalent to calling `self.go(-1)` from a component handler.

```cpp
// Navigator member
void forward() const;
```

Inline shorthand for `go(1)`: steps one entry forward in the router's in-memory history stack (`HistoryAction::Pop`) when `router` is non-null and a forward entry exists, otherwise does nothing.

Example (`Navigator_forward.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Navigator& self) {
  return self.forward();
}
```

Calls `self.forward()` on a `const Navigator&` to navigate one step forward in the router's in-memory history stack (`HistoryAction::Pop`), equivalent to calling `self.go(1)` after moving back.

```cpp
enum class BlockerState : u8 {
  Unblocked, Blocked
};
```

`u8` enum describing whether a `Blocker` from `use_blocker` / `use_blocker_if` is currently holding a navigation:

- `BlockerState::Unblocked`: no navigation is currently blocked by this blocker.
- `BlockerState::Blocked`: a navigation was stopped by this blocker; inspect `Blocker::next_path()` and `Blocker::action`, then call `proceed()` or `reset()`.

Example (`type_BlockerState.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = BlockerState::Unblocked;
```

References `BlockerState::Unblocked` as a `constexpr` enum value representing the idle state of a route blocker when no pending navigation is being held for user confirmation.

```cpp
struct BlockerArgs {
  const Location& current;
  Str next_path;
  HistoryAction action;
};
```

Arguments passed to the predicate of `use_blocker_if`:

- `current`: `const Location&` of the currently shown location.
- `next_path`: normalized absolute destination path of the proposed navigation.
- `action`: `HistoryAction` (`Push`, `Replace`, or `Pop`) of the proposed navigation.

Example (`type_BlockerArgs.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

auto example(Fn<bool(const BlockerArgs&)> should_block) {
  return use_blocker_if(should_block);
}
```

Passes a `Fn<bool(const BlockerArgs&)>` predicate to `use_blocker_if(should_block)` so a component can selectively intercept navigations based on the current location, destination path, or proposed history action.

```cpp
struct Blocker {
  BlockerState state = BlockerState::Unblocked;
  HistoryAction action = HistoryAction::Push;
  bool operator==(const Blocker&) const = default;
  Str next_path() const;
  void proceed() const;
  void reset() const;
};
```

Trivially copyable, value-comparable handle returned by `use_blocker` and `use_blocker_if`:

- `state`: `BlockerState::Unblocked` or `BlockerState::Blocked`.
- `action`: `HistoryAction` of the blocked navigation when `state == BlockerState::Blocked` (`HistoryAction::Push` otherwise).
- `next_path()`, `proceed()`, `reset()`: inspect, allow, or cancel the blocked navigation. All operations no-op if `router == nullptr` or this blocker is not the one currently blocking.

Example (`type_Blocker.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Blocker& self) {
  return self.reset();
}
```

Calls `self.reset()` on a `const Blocker&` handle to discard a blocked navigation and return the blocker to `BlockerState::Unblocked`, keeping the user on the current page without running loaders.

```cpp
// Blocker member
bool operator==(const Blocker&) const = default;
```

Defaulted memberwise equality comparing `router`, `index`, `gen`, `state`, and `action` so a `Blocker` can be used directly as an effect or memo dependency when its blocked state changes.

Example (`Blocker_operator.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

// A Blocker changes when it blocks a navigation or lets it go.
bool example(const Blocker& before, const Blocker& now) { return before == now; }
```

Compares two `Blocker` handles with `before == now` to detect whether a blocker changed identity, transitioned between `Unblocked` and `Blocked`, or updated its pending navigation `HistoryAction`.

```cpp
// Blocker member
Str next_path() const;
```

Returns the normalized absolute destination path string of the navigation currently intercepted by this `Blocker`, or an empty `Str` if `router == nullptr` or this blocker is not the one currently holding a navigation.

Example (`Blocker_next_path.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Blocker& self) {
  return self.next_path();
}
```

Calls `self.next_path()` on a `const Blocker&` handle to retrieve the normalized destination path that was intercepted, useful for displaying where the user is navigating inside a confirmation dialog.

```cpp
// Blocker member
void proceed() const;
```

Unblocks and resumes the intercepted navigation without consulting blockers again. For a blocked `Pop` navigation, locates the original target history entry by its `key` (falling back to `Push` if that entry was dropped while blocked).

Example (`Blocker_proceed.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Blocker& self) {
  return self.proceed();
}
```

Calls `self.proceed()` on a `const Blocker&` handle after the user confirms discarding unsaved changes, immediately unblocking and resuming the intercepted navigation without re-evaluating route blockers on the current page.

```cpp
// Blocker member
void reset() const;
```

Unblocks and drops the intercepted navigation, resetting this blocker back to `BlockerState::Unblocked` while keeping the currently committed location and history stack untouched; no-op when not blocking.

Example: `type_Blocker.inc`, above.

```cpp
struct RouterOptions {
  Str initial = "/";
  u64 initial_state = 0;
  u32 max_history = 100;
  PageFn not_found = nullptr;
  PageFn error = nullptr;
};
```

Configuration passed to `Router`'s constructor:

- `initial` (`"/"`): initial path navigated to during construction (copied internally and normalized under `"/"`; blockers do not run on the initial navigation).
- `initial_state` (`0`): `Location::state` for the initial history entry.
- `max_history` (`100`): maximum number of entries kept in the history ring (clamped to at least `1`; oldest entries are evicted first when full).
- `not_found` (`nullptr`): `PageFn` rendered when no route matches the path; when `nullptr`, falls back to `error`, and if that is also `nullptr`, to the built-in default error view.
- `error` (`nullptr`): root error boundary `PageFn` rendered when a loader fails and no route in the matched chain at or above the failure defines `Route::error` (when `nullptr`, renders a plain error message view).

Example (`type_RouterOptions.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

auto example(const RouterOptions& value) { return value.initial; }
```

Reads `value.initial` from a `const RouterOptions&` (which defaults to `"/"`) to inspect the initial path that `Router` normalizes and navigates to immediately during construction before any UI mounts.

```cpp
struct Router {
  template<usize N> explicit Router(const Route* const (&routes)[N], const RouterOptions& o = {});
  Router(Slice<const Route* const> routes, const RouterOptions& o = {});
  ~Router();
  void navigate(Str to, const NavigateOptions& o = {});
  void navigate(const Route& r, const NavigateOptions& o = {});
  template<typename P> void navigate(const RouteOf<P>& r, const P& params, const NavigateOptions& o = {});
  void go(i32 delta);
  void back();
  void forward();
  bool can_go(i32 delta) const;
  void revalidate();
  const Location& location() const;
  Slice<const RouteMatch* const> matches() const;
  Navigation navigation() const;
  u32 history_length() const;
  const Route* match(Str path, Params* params = nullptr);
};
```

Non-copyable, single-threaded (UI thread) router owning the compiled route trie, history ring, active/pending snapshots, loader slots, and `keep_alive` cache. Must outlive the UI tree that mounts `RouterProvider` (unmount the UI before destroying `Router`; debug builds log if destroyed while mounted).

- **Construction**: accepts a fixed array `const Route* const (&routes)[N]` or a `Slice<const Route* const>` plus `RouterOptions`. Compiles the table once (invalid routes are logged and skipped) and performs the initial navigation to `o.initial`.
- **Re-entrancy**: navigation or `revalidate()` calls triggered from inside a loader, `on_cancel`, or blocker predicate queue (latest navigation wins) and execute immediately once the current step drains.

Example (`type_Router.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Router& self) {
  return self.go(1);
}
```

Calls `self.go(1)` on a `Router&` to move one entry forward in the router's history stack from outside component hooks, such as from an application menu command or global keyboard shortcut.

```cpp
// Router member
void navigate(Str to, const NavigateOptions& o = {});
```

Path overload `void navigate(Str to, const NavigateOptions& o = {})` resolving `to` relative to the current location's deepest matched route (or relative to the current path if unmatched, or `"/"` if absolute). Pushing the exact same normalized path as the currently shown location automatically converts to `HistoryAction::Replace`.

Example (`Router_navigate.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Router& self) {
  return self.navigate("Notes");
}
```

Calls `self.navigate("Notes")` on a `Router&` to navigate relative to the current location's deepest matched route using default `NavigateOptions` (push history entry, `Relative::Route` resolution, and scroll offset reset).

```cpp
// Router member
void navigate(const Route& r, const NavigateOptions& o = {});
```

Route overload `void navigate(const Route& r, const NavigateOptions& o = {})` formatting `r`'s compiled absolute path with no parameter values (logging if `r` requires missing `:param` values) and navigating with options `o`.

Example (`Router_navigate2.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Router& self, const Route& r) {
  return self.navigate(r);
}
```

Calls `self.navigate(r)` on a `Router&` with a parameter-free `const Route&` to jump straight to that route's compiled absolute path without manually formatting a path string.

```cpp
// Router member
template<typename P> void navigate(const RouteOf<P>& r, const P& params, const NavigateOptions& o = {});
```

Typed route overload `template<typename P> void navigate(const RouteOf<P>& r, const P& params, const NavigateOptions& o = {})` formatting `r` using the compile-time checked `params` struct and navigating with options `o`.

Example (`Router_navigate3.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

struct NoteParams { Str id; };
constexpr auto note = route<NoteParams>({.path = "/notes/:id"});
void example(Router& nav) { nav.navigate(note, {.id = "23"}); }
```

Defines a typed `RouteOf<NoteParams>` for `"/notes/:id"` and calls `nav.navigate(note, {.id = "23"})` on a `Router&` to format and navigate directly to `"/notes/23"` with compile-time checked parameters.

```cpp
// Router member
void go(i32 delta);
```

Moves `delta` entries in the in-memory history stack (`HistoryAction::Pop`). No-op if `delta == 0`, the stack is empty, or the target index is out of range. If a `Pop` navigation is already loading, computes the new target relative to the pending `Pop`'s target entry so repeated back/forward clicks step further through history.

Example: `type_Router.inc`, above.

```cpp
// Router member
void back();
```

Inline shorthand for `go(-1)`: steps one entry backward in the router's in-memory history stack (`HistoryAction::Pop`) when a previous entry exists, or does nothing at the oldest entry.

Example (`Router_back.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Router& self) {
  return self.back();
}
```

Calls `self.back()` on a `Router&` to move one entry backward in the router's in-memory history stack (`HistoryAction::Pop`) when a prior entry exists, equivalent to calling `self.go(-1)`.

```cpp
// Router member
void forward();
```

Inline shorthand for `go(1)`: steps one entry forward in the router's in-memory history stack (`HistoryAction::Pop`) when a forward entry exists, or does nothing at the newest entry.

Example (`Router_forward.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Router& self) {
  return self.forward();
}
```

Calls `self.forward()` on a `Router&` to move one entry forward in the router's in-memory history stack (`HistoryAction::Pop`) after previously navigating back, equivalent to calling `self.go(1)`.

```cpp
// Router member
bool can_go(i32 delta) const;
```

Returns `true` when the history stack is non-empty and `0 <= index + delta < history_length()` relative to the currently committed entry (`can_go(0)` is `true` whenever `history_length() > 0`), and `false` otherwise.

Example (`Router_can_go.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Router& self) {
  return self.can_go(1);
}
```

Calls `self.can_go(1)` on a `const Router&` to check whether a forward entry exists relative to the committed history index, useful for enabling or disabling back and forward toolbar buttons.

```cpp
// Router member
void revalidate();
```

Re-runs loaders for the current matches after underlying data changes:

- If a non-revalidation navigation is currently loading, restarts that pending navigation with all loaders running fresh (skipping blockers since it already passed them).
- Otherwise reloads the currently shown location in place (`HistoryAction::Replace`, `preserve_scroll = true`, preserving the entry's `key` and saved scroll offsets). Current pages stay mounted with their state until all loaders complete (no `pending` fallback components are shown), and blockers are consulted only if a loader calls `Load::redirect`.
- Safe to call re-entrantly from a loader or callback (deferred until the active step completes).

Example (`Router_revalidate.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Router& self) {
  return self.revalidate();
}
```

Calls `self.revalidate()` on a `Router&` after a mutation to re-run every active route loader in place while keeping current pages mounted and preserving their component state and scroll offsets.

```cpp
// Router member
const Location& location() const;
```

Returns `const Location&` for the router's currently committed and shown snapshot (path, state, key, history index, and action), or a static fallback `Location{.path = "/"}` when no snapshot is currently shown.

Example (`Router_location.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Router& self) {
  return self.location();
}
```

Calls `self.location()` on a `const Router&` to read the currently committed `Location` (normalized path, state, key, history index, and `HistoryAction`) from outside a mounted UI component tree.

```cpp
// Router member
Slice<const RouteMatch* const> matches() const;
```

Returns `Slice<const RouteMatch* const>` for the currently shown snapshot's route chain, ordered from root (depth `0`) down to the leaf match, or an empty slice when the location did not match any route.

Example (`Router_matches.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Router& self) {
  return self.matches();
}
```

Calls `self.matches()` on a `const Router&` to inspect the full root-to-leaf chain of active `RouteMatch` entries, useful for building breadcrumbs, computing window titles, or inspecting route handles outside hooks.

```cpp
// Router member
Navigation navigation() const;
```

Returns a `Navigation` snapshot reporting `NavigationState::Loading` (with the pending target `path` and `action`) while an asynchronous navigation is waiting on route loaders, or `NavigationState::Idle` when no navigation is pending.

Example (`Router_navigation.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Router& self) {
  return self.navigation();
}
```

Calls `self.navigation()` on a `const Router&` to poll whether an asynchronous route transition is currently loading and inspect its normalized destination path and `HistoryAction` from outside component hooks.

```cpp
// Router member
u32 history_length() const;
```

Returns the total number of entries currently stored in the router's bounded in-memory history ring, ranging from `1` immediately after construction up to `max(RouterOptions::max_history, 1)`.

Example (`Router_history_length.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Router& self) {
  return self.history_length();
}
```

Calls `self.history_length()` on a `const Router&` to retrieve the total count of entries currently retained in the router's bounded in-memory history ring for history diagnostics or navigation controls.

```cpp
// Router member
const Route* match(Str path, Params* params = nullptr);
```

Pure lookup matching `path` against the compiled trie without navigating or mutating history. Returns the deepest matched `const Route*`, or `nullptr` if no route matches (or if `path` exceeds `64` segments). When `params` is non-null and a match succeeds, writes cumulative `Params` whose slice remains valid until the next `Router::match` call and whose `value` views borrow directly from `path`.

Example (`Router_match.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Router& self) {
  return self.match("/notes");
}
```

Calls `self.match("/notes")` on a `Router&` to test which `const Route*` in the compiled route table handles `"/notes"` without triggering navigation, running loaders, or modifying history state.

```cpp
bool route_path(const Route& r, Slice<const Str> values, String* out);
```

Formats `r`'s full absolute path (walking ancestors up to `32` levels) into `*out` (`out` is cleared first, writing `"/"` when no segments remain), substituting `values` in path order for `:param` and `*` splat segments (stripping one leading `'/'` from a supplied value if present). Returns `true` when every `:param` received a non-empty value (an empty or omitted `*` splat is valid and omitted without returning `false`); when a `:param` value is missing or empty, writes the literal `":name"` placeholder into `*out` and returns `false`.

Example (`route_path.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

auto example(const Route& r, Slice<const Str> values, String* out) {
  return route_path(r, values, out);
}
```

Calls `route_path(r, values, out)` to expand a `Route`'s ancestor-to-leaf pattern with positional parameter values into a caller-provided `String`, returning `true` only when every required `:param` received a non-empty value.

```cpp
Str href(const Route& r);
```

Formats parameter-free route `r`'s full path via `route_path` and returns a `Str` copy allocated in the active render region (suitable for `LinkProps::to` or anchor `href` attributes).

Example: `type_Route.inc`, above.

```cpp
template<typename P> Str href(const RouteOf<P>& r, const P& params);
```

Typed overload `template<typename P> Str href(const RouteOf<P>& r, const P& params)` that formats `r` with the compile-time checked `params` struct and copies the resulting absolute path into the active render region.

Example (`href2.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

struct NoteParams { Str id; };
constexpr auto note = route<NoteParams>({.path = "/notes/:id"});
Str example() { return href(note, {.id = "23"}); }
```

Formats the typed `RouteOf<NoteParams>` (`"/notes/:id"`) with `{.id = "23"}` via `href(note, {.id = "23"})`, returning the string `"/notes/23"` backed by the UI render region for the current frame.

```cpp
template<typename... C> Node* RouterProvider(Router* router, C&&... children);
```

Top-level provider template `RouterProvider(Router* router, C&&... children)` that supplies `router` to all router hooks and components below it:

- Renders `children...` wrapped in a fragment if any children are passed (for an app shell around an `Outlet`), or renders a root `Outlet()` directly when called with no children. Returns `nullptr` if `router` is `nullptr`.
- Registers document-level history navigation listeners while mounted: `Alt+Left` / `Alt+Right` (`KeyDown`, skipped when prevented, under `Document::modal`, with other modifiers, or when an editable target has focus) and mouse `X1` / `X2` (`PointerUp`, skipped when prevented, under `Document::modal`, or pressed while `Document::modal` was open).
- Restores or resets registered `use_scroll_restoration` containers in a layout effect after committed navigations once no showing level is still `Pending`.

Example (`RouterProvider.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

Node* example() {
  static constexpr auto overview = +[]() -> Node* {
    return div("flex flex-col gap-1",
                 div("text-sm font-medium text-foreground", "Overview"),
                 div("text-xs text-muted-foreground", "Active route rendered inside RouterProvider."));
  };
  static constexpr auto shell = +[]() -> Node* {
    return div(
        "flex w-full overflow-hidden rounded-lg border border-border bg-card text-card-foreground shadow-sm",
        el(Tag::Nav, "flex w-28 flex-col gap-1 border-r border-border bg-muted/40 p-2 text-xs",
             Link({.to = "/",
                   .classes = "rounded px-2 py-1 text-muted-foreground data-[active=true]:bg-accent "
                              "data-[active=true]:font-medium data-[active=true]:text-accent-foreground",
                   .end = true},
                  "Overview"),
             Link({.to = "/settings",
                   .classes = "rounded px-2 py-1 text-muted-foreground data-[active=true]:bg-accent "
                              "data-[active=true]:text-accent-foreground"},
                  "Settings")),
        el(Tag::Main, "flex-1 p-3", Outlet()));
  };
  static constexpr Route kRoot = {.path = "/", .component = shell};
  static constexpr Route kIndex = {.parent = &kRoot, .index = true, .component = overview};
  static constexpr const Route* kRoutes[] = {&kRoot, &kIndex};
  static Router router(kRoutes);
  return RouterProvider(&router);
}
```

Builds a two-route table (`kRoot` shell layout with sidebar `Link` items and `Outlet`, plus `kIndex` overview page), constructs a `Router`, and mounts the app inside `RouterProvider(&router)`.

```cpp
struct OutletProps {
  Str classes;
  bool transitions = false;
  bool operator==(const OutletProps&) const = default;
};
```

Configuration for `Outlet`:

- `classes`: utility classes applied to each page wrapper element (`data-slot="route"`). When empty (default), applies `"contents"` so the wrapper introduces no layout box.
- `transitions` (`false`): when `true`, keeps the leaving page mounted with `data-state="closed"` and `inert` via `use_presence` (`ui/anim.h`) until its wrapper's exit animation or transitions end, then unmounts it (or adds `hidden` if `keep_alive`). Style the wrapper with animation classes and stack entering/leaving slots in a grid cell (for example `col-start-1 row-start-1`).

```cpp
// OutletProps member
bool operator==(const OutletProps&) const = default;
```

Compares `classes` by pointer-and-length view identity (`ptr` and `len`, not character-by-character content) and `transitions` by value so `Outlet` skips rerendering when its props have not changed.

Example (`type_OutletProps.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const OutletProps& self, const OutletProps& arg0) {
  return self.operator==(arg0);
}
```

Calls `self.operator==(arg0)` on two `const OutletProps&` structs to test whether their wrapper `classes` views and `transitions` flags match for component memoization when rerendering an `Outlet`.

```cpp
inline Node* Outlet(const OutletProps& p = {});
```

Inline component helper `Outlet(const OutletProps& p = {})` that renders the matched child route at the enclosing layout's depth (or depth `0` inside `RouterProvider`'s shell). Each slot wrapper carries `data-slot="route"` and `data-state="open"` (active) or `"closed"` (exiting or hidden by `keep_alive`); inactive wrappers also carry `inert=""` (so pointer events, focus, and assistive technology reach the entering page) and non-exiting inactive `keep_alive` wrappers carry `hidden=""`.

Example (`Outlet.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

Node* example() {
  static constexpr auto note_view = +[]() -> Node* {
    return div("rounded-md bg-muted/40 p-3 text-xs text-muted-foreground",
                 "Child route content mounted at Outlet().");
  };
  static constexpr auto docs_layout = +[]() -> Node* {
    return div("flex w-full flex-col gap-2 rounded-lg border border-border bg-card p-3 text-card-foreground",
                 div("flex items-center justify-between text-xs",
                       txt("font-medium text-foreground", "Docs layout"),
                       txt("text-muted-foreground", "/docs/intro")),
                 Outlet({.classes = "block"}));
  };
  static constexpr Route kDocs = {.path = "/docs", .component = docs_layout};
  static constexpr Route kIntro = {.parent = &kDocs, .path = "intro", .component = note_view};
  static constexpr const Route* kRoutes[] = {&kDocs, &kIntro};
  static Router router(kRoutes, {.initial = "/docs/intro"});
  return RouterProvider(&router);
}
```

Defines a parent `kDocs` layout route rendering a header and `Outlet(u, {.classes = "block"})` together with a child `kIntro` route at `"/docs/intro"`, showing how nested route content mounts into its parent's outlet.

```cpp
struct LinkProps {
  Str to;
  const Route* route = nullptr;
  Str classes;
  bool end = false;
  bool replace = false;
  bool preserve_scroll = false;
  Relative relative = Relative::Route;
  u64 state = 0;
  bool operator==(const LinkProps&) const = default;
};
```

Configuration for `Link` and `use_link`:

- `to`: absolute (`"/docs"`) or relative (`"../settings"`) destination path. Ignored when `route` is non-null.
- `route` (`nullptr`): optional parameter-free `const Route*` target (for typed routes with parameters, pass `.to = href(route, params)`).
- `classes`: utility classes applied by `Link` to its `Tag::A` anchor (ignored by `use_link`, where the caller styles its own anchor).
- `end` (`false`): when `true`, active only on an exact path match; when `false`, active on exact match or on descendant paths separated by `'/'` (note `"/"` is only active on exact `"/"` even when `end` is `false`).
- `replace` (`false`), `preserve_scroll` (`false`), `relative` (`Relative::Route`), `state` (`0`): forwarded to navigation when activated.

Example (`type_LinkProps.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

LinkProps example() { return {.to = "/notes"}; }
```

Constructs a `LinkProps` aggregate targeting `"/notes"` with default prefix matching (`end = false`), push history behavior, scroll reset (`preserve_scroll = false`), and route-relative resolution (`Relative::Route`) for `Link` or `use_link`.

```cpp
// LinkProps member
bool operator==(const LinkProps&) const = default;
```

Compares `to` and `classes` by pointer-and-length view identity (`ptr` and `len`) and compares `route`, `end`, `replace`, `preserve_scroll`, `relative`, and `state` by value for component rerender skipping.

Example (`LinkProps_operator.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const LinkProps& self, const LinkProps& arg0) {
  return self.operator==(arg0);
}
```

Calls `self.operator==(arg0)` on two `const LinkProps&` structs to test whether two link configurations hold identical target string views, `Route*` pointers, active-matching flags, and history navigation options.

```cpp
template<typename... C> Node* Link(const LinkProps& p, C&&... children);
```

Anchor component template `Link(const LinkProps& p, C&&... children)` that renders a `Tag::A` element wired with `use_link` and `link_anchor`. Carries `href`, `data-active="true"|"false"`, and `aria-current="page"` while active; navigates on click unless a descendant handler called `e.prevent_default()`. Only links whose `active` boolean flips rerender on navigation.

Example (`Link.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

Node* example() {
  static constexpr auto nav_page = +[]() -> Node* {
    constexpr Str kLink =
        "rounded-md px-3 py-1.5 text-sm text-muted-foreground transition-colors "
        "data-[active=true]:bg-accent data-[active=true]:font-medium data-[active=true]:text-accent-foreground";
    return el(Tag::Nav, "flex items-center gap-1 rounded-lg border border-border bg-card p-1.5",
                Link({.to = "/", .classes = kLink, .end = true}, "Home"),
                Link({.to = "/notes", .classes = kLink}, "Notes"),
                Link({.to = "/archive", .classes = kLink}, "Archive"));
  };
  static constexpr Route kNotes = {.path = "/notes", .component = nav_page};
  static constexpr const Route* kRoutes[] = {&kNotes};
  static Router router(kRoutes, {.initial = "/notes"});
  return RouterProvider(&router);
}
```

Mounts a `Router` initialized at `"/notes"` inside `RouterProvider` and renders three `Link` items (`Home` with `end = true`, active `Notes`, and `Archive`) styled via `data-[active=true]:` variants so only the active link highlights.

```cpp
struct RouteError {
  bool not_found = false;
  Str message;
  const Route* route = nullptr;
  Str path;
};
```

Error description returned by `use_route_error()` inside an error boundary or not-found page:

- `not_found`: `true` when no route matched `path`; `false` when a loader called `Load::reject`.
- `message`: `"not found"` when `not_found` is `true`, otherwise the loader's copied reject message.
- `route`: `const Route*` whose loader failed (`nullptr` for not-found errors or outside a snapshot).
- `path`: normalized path of the failed or unmatched location.

Example (`type_RouteError.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

auto example(const RouteError& value) { return value.not_found; }
```

Reads `value.not_found` from a `const RouteError&` inside a route error boundary or fallback page to distinguish an unmatched path (`not_found == true`) from a route loader failure (`Load::reject`).

```cpp
Router* use_router(Site site = Site());
```

Component hook returning the enclosing `Router*` supplied by the nearest ancestor `RouterProvider`, or `nullptr` if called outside any `RouterProvider` (does not subscribe the component to navigation rerenders).

Example (`use_router.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return use_router();
}
```

Calls `use_router()` inside a component mounted below `RouterProvider` to obtain the active `Router*` for imperative inspection, matching paths with `Router::match`, checking `can_go`, or triggering `revalidate`.

```cpp
const Location& use_location(Site site = Site());
```

Component hook returning `const Location&` for the snapshot the calling component's page displays (or a static fallback `Location{.path = "/"}` outside `RouterProvider`). Subscribes the component to rerender when that snapshot changes; pages frozen by `keep_alive` or exit transitions keep seeing the location they displayed when left.

Example (`use_location.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return use_location();
}
```

Calls `use_location()` inside a component mounted below `RouterProvider` to read the currently displayed snapshot's `Location` and subscribe the component to rerender whenever that location changes.

```cpp
Params use_params(Site site = Site());
```

Component hook returning the calling route's cumulative `Params` (root down to the calling route), or an empty `Params{}` when called outside a route. Layouts do not see child route parameters; use `use_matches` to inspect deeper levels.

Example (`use_params.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return use_params();
}
```

Calls `use_params()` inside a route component to read the untyped `Params` view containing all cumulative `:param` and `*` splat values captured from the root ancestor down to the calling route.

```cpp
template<typename P> P use_params(const RouteOf<P>&, Site site = Site());
```

Typed overload `template<typename P> P use_params(const RouteOf<P>&, Site site = Site())` returning `use_params(site).as<P>()`, unpacking cumulative parameters in path order directly into `P`.

Example (`use_params2.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

struct NoteParams { Str id; };
constexpr auto note = route<NoteParams>({.path = "/notes/:id"});
NoteParams example() { return use_params(note); }
```

Declares a typed `RouteOf<NoteParams>` for `"/notes/:id"` and calls `use_params(note)` inside a route component to unpack the matched `:id` parameter directly into a `NoteParams` struct without string lookups.

```cpp
const RouteMatch* use_route(Site site = Site());
```

Component hook returning the calling route's `const RouteMatch*`, or `nullptr` when called outside any route (for example directly inside `RouterProvider`'s app shell or in a not-found page).

Example (`use_route.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return use_route();
}
```

Calls `use_route()` inside a route component to obtain its `const RouteMatch*` for inspecting `pathname`, `pathname_base`, `depth`, `status`, or route metadata such as `title` and `handle`.

```cpp
Slice<const RouteMatch* const> use_matches(Site site = Site());
```

Component hook returning `Slice<const RouteMatch* const>` for the full root-to-leaf matched chain of the location the calling component displays (empty outside `RouterProvider` or on a not-found snapshot), useful for rendering breadcrumbs and resolving window titles.

Example (`use_matches.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return use_matches();
}
```

Calls `use_matches()` inside a layout shell or breadcrumb bar component to retrieve the full root-to-leaf slice of active `RouteMatch` pointers for the location currently displayed.

```cpp
Navigator use_navigate(Site site = Site());
```

Component hook returning a value-comparable `Navigator` bound to the enclosing `Router` and the calling component's route match (or root outside routes). Returns a null no-op `Navigator` if called outside `RouterProvider`.

Example (`use_navigate.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return use_navigate();
}
```

Calls `use_navigate()` inside a component to obtain a trivially copyable, value-comparable `Navigator` handle safe to capture in button `on_click` callbacks and pass as a `use_effect` dependency.

```cpp
Navigation use_navigation(Site site = Site());
```

Component hook returning the current `Navigation` (`Idle` or `Loading` with pending `path` and `action`) and subscribing the component to rerender whenever the router's pending navigation state or target changes.

Example (`use_navigation.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return use_navigation();
}
```

Calls `use_navigation()` inside an app shell or header component to subscribe to pending transitions and display a loading indicator while asynchronous route loaders run before the next page commits.

```cpp
RouteError use_route_error(Site site = Site());
```

Component hook for error boundaries (`Route::error`, `RouterOptions::error`, `RouterOptions::not_found`) returning `RouteError` describing either the unmatched path (`not_found == true`) or the shallowest failed loader in the displayed snapshot's matched route chain.

Example (`use_route_error.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return use_route_error();
}
```

Calls `use_route_error()` inside a route or root error component to retrieve the `RouteError` describing the failed `Route*`, copied reject message, `not_found` flag, and normalized location path.

```cpp
Blocker use_blocker(bool when, Site site = Site());
```

Component hook blocking navigations whenever `when` is `true` while the calling component's page is showing (blockers in `keep_alive` hidden pages, exiting pages, or below an error boundary do not block). Returns a `Blocker` whose `state` switches to `BlockerState::Blocked` when a navigation is intercepted.

Example (`use_blocker.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return use_blocker(true);
}
```

Calls `use_blocker(true)` inside an editor page component to hold outgoing navigations while unsaved edits remain, returning a `Blocker` handle for rendering a confirm-or-cancel dialog.

```cpp
Blocker use_blocker_if(Fn<bool(const BlockerArgs&)> should_block, Site site = Site());
```

Component hook like `use_blocker`, but evaluates `should_block(const BlockerArgs&)` for each proposed navigation (while the calling page is showing) so callers can allow specific targets or history actions while blocking others.

Example: `type_BlockerArgs.inc`, above.

```cpp
Ref<Element*> use_scroll_restoration(Site site = Site());
```

Component hook returning a `Ref<Element*>` to attach to a scrollable element (`->ref(use_scroll_restoration())`). Each call site in a route is keyed by its source `Site` and route identity; at most `4` showing scroll containers are saved per history entry (debug builds log once if exceeded). `Pop` navigations restore saved offsets once the committed page finishes loading; `Push`/`Replace` reset showing containers to `{0, 0}` unless `preserve_scroll` is `true` (kept-alive pages returning from hidden state preserve their live scroll offsets).

Example (`use_scroll_restoration.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return use_scroll_restoration();
}
```

Calls `use_scroll_restoration()` inside a page or shell component to obtain a `Ref<Element*>` that registers a scrollable element with `RouterProvider` for automatic per-history-entry scroll saving and restoration.

```cpp
template<typename T> const T& use_loader_data(Site site = Site());
```

Template hook `template<typename T> const T& use_loader_data(Site site = Site())` returning the typed loader value resolved for the calling component's route match. If called outside a route or if no value of exact type `T` was resolved, logs once in debug builds and returns a default-constructed static `T`.

Example (`use_loader_data.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

int example() { return use_loader_data<int>(); }
```

Calls `use_loader_data<int>()` inside a route component to read the typed `int` value resolved by its own `Route::loader`, falling back to a default-constructed `0` if absent or mismatched.

```cpp
template<typename T> const T& use_loader_data(const Route& route, Site site = Site());
```

Ancestor overload `template<typename T> const T& use_loader_data(const Route& route, Site site = Site())` walking upward from the calling route's match to find `route` in its ancestor chain and returning that ancestor's resolved `T` value (or a default-constructed static `T` with a one-time debug log if not found or mismatched).

Example (`use_loader_data2.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

int example(const Route& note) { return use_loader_data<int>(note); }
```

Calls `use_loader_data<int>(note)` inside a nested child route to walk upward through matched ancestors and read the typed `int` loader value resolved by the ancestor `note` route.

```cpp
struct LinkBehavior {
  Str href;
  bool active = false;
  Fn<void(Event&)> on_click;
};
```

Return struct of `use_link` for custom anchor components (such as breadcrumb, sidebar, or navigation menu links):

- `href`: resolved absolute path string stored in the UI render region.
- `active`: `true` when the router's shown location matches `href` according to `LinkProps::end`.
- `on_click`: `Fn<void(Event&)>` click handler that ignores already-prevented events, calls `e.prevent_default()`, and navigates to `href` with `replace`, `state`, and `preserve_scroll`.

```cpp
LinkBehavior use_link(const LinkProps& p, Site site = Site());
```

Component hook returning `LinkBehavior` for `p` without creating a DOM element. Subscribes the calling component to rerender only when `active` changes (not on every navigation), matching `Link`'s performance characteristics. `LinkProps::classes` is ignored by `use_link`.

```cpp
Node* link_anchor(Node* anchor, const LinkBehavior& b);
```

Applies `LinkBehavior` `b` to an anchor `Node*` (`Tag::A`) created by `el(Tag::A, ...)`: sets `href`, `data-active="true"|"false"`, `aria-current="page"` (when `b.active` is `true`), attaches `b.on_click` on `EventType::Click`, and returns `anchor`.

Example (`reading_link.inc`):

```cpp
#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

Node* example() {
  static constexpr auto custom_links = +[]() -> Node* {
    LinkBehavior reading = use_link({.to = "/reading"});
    LinkBehavior drafts = use_link({.to = "/drafts"});
    constexpr Str kItem =
        "rounded-md border border-transparent px-3 py-1.5 text-sm text-muted-foreground "
        "data-[active=true]:border-border data-[active=true]:bg-accent "
        "data-[active=true]:font-medium data-[active=true]:text-accent-foreground";
    return el(Tag::Nav, "flex items-center gap-2 rounded-lg border border-border bg-card p-2",
                link_anchor(el(Tag::A, kItem, "Reading list"), reading),
                link_anchor(el(Tag::A, kItem, "Drafts"), drafts));
  };
  static constexpr Route kReading = {.path = "/reading", .component = custom_links};
  static constexpr const Route* kRoutes[] = {&kReading};
  static Router router(kRoutes, {.initial = "/reading"});
  return RouterProvider(&router);
}
```

Mounts a `Router` at `"/reading"` inside `RouterProvider` and wires two custom `Tag::A` elements using `use_link` and `link_anchor`, highlighting the active `"Reading list"` link via `data-[active=true]:` classes.
