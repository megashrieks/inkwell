#pragma once
// Router: the app's pages as routes, React Router style. Routes are declared as one table in code:
// nested routes (a layout renders an Outlet where its matched child shows), :params and * splats.
// Navigation is a jump between pages, by route constants or by paths relative to the current route
// (no URL scheme, no deep links from outside the app). An in-memory history goes back and forward
// (Alt+Left / Alt+Right and the mouse's back and forward buttons, at the window level), restores
// scroll positions per entry and can be blocked (unsaved changes). Loaders load a route's data
// before it shows: synchronously, or completed later on the UI thread, with pending and error UI
// and cancellation. Pages unmount when left unless their route keeps them alive, and the page being
// left can stay mounted while its exit animation runs (route transitions).
//
//   // The table: parents before their children, paths relative to the parent.
//   namespace routes {
//   inline constexpr Route Root = {.path = "/", .component = AppShell};  // AppShell renders Outlet()
//   inline constexpr Route Home = {.parent = &Root, .index = true, .component = HomePage, .title = "Home"};
//   struct DocParams { Str id; };
//   inline constexpr auto Doc = route<DocParams>({.parent = &Root, .path = "docs/:id", .component = DocPage,
//                                                 .loader = load_doc, .pending = DocSkeleton});
//   inline constexpr Route Missing = {.parent = &Root, .path = "*", .component = NotFoundPage};
//   inline constexpr const Route* kTable[] = {&Root, &Home, &Doc, &Missing};
//   }
//
//   Router router(routes::kTable);          // compiles the table once, goes to "/"
//   rt.mount(App, AppProps{&router});       // App returns RouterProvider(p.router)
//
//   Node* AppShell() {
//     return div("flex h-screen",
//                   el(Tag::Nav, "w-56", Link({.to = "/", .end = true}, "Home"),
//                         Link({.to = href(routes::Doc, {.id = "1"})}, "Doc 1")),
//                   el(Tag::Main, "flex-1 overflow-auto", Outlet())->ref(use_scroll_restoration()));
//   }
//   Node* DocPage() {
//     DocParams p = use_params(routes::Doc);           // {.id = "42"}
//     const DocData& doc = use_loader_data<DocData>();
//     Navigator navigate = use_navigate();
//     return div("p-6", txt("text-xl", doc.title.str()),
//                   Button({.on_click = [navigate] { navigate.back(); }}, "Back"),
//                   Button({.on_click = [navigate] { navigate(routes::Doc, {.id = "43"}); }}, "Next"),
//                   Link({.to = "../settings"}, "Settings"));
//   }
//   void load_doc(const LoaderArgs& a, Load load) {  // or later: a worker posts load.resolve(...) back
//     load.resolve(DocData{.title = String(a.params.get("id"))});
//   }
//
// Matching. The table compiles once into a trie of path segments: a navigation splits the target
// path into segments and walks it (a hash lookup per segment), no pattern parsing. At each segment
// a static segment beats a :param, which beats a * splat (backtracking when the rest does not
// match); at the end of the path an index route beats its ancestors, which beat a splat. Routes with
// a path or index flag can end a match; pathless routes are layouts around their children. Segments
// are whole: "docs", ":id", or "*" (last only, matches the rest, slashes included, possibly nothing).
// Matching is case-sensitive; empty segments are ignored ("/docs/" is "/docs"). A path that matches
// nothing shows RouterOptions::not_found (or the root error boundary).
//
// Relative paths resolve like React Router's: "child" and "./child" below the calling route,
// leading ".." segments go up one route each (Relative::Route, the default: pathless and index
// routes do not count) or one path segment each (Relative::Path), then ".." and "." in the rest
// apply to path segments. Absolute paths start with "/". Components outside the routes (an app
// shell around the Outlet, RouterProvider's children) resolve from the root; Router::navigate from
// the current location's deepest route. Typed routes format their path from a params struct:
// navigate(routes::Doc, {.id = "42"}) goes to "/docs/42".
//
// Rendering. RouterProvider renders the matched chain: each Outlet renders the page of its level,
// wrapped in an element (OutletProps::classes, "contents" by default) that carries data-slot="route"
// and data-state ("open"; "closed" while leaving). A navigation re-renders only what changed: the
// Outlets of the chain (tiny), the pages whose own match changed (another route, other params,
// new loader data) and the components that read the location; layouts above the change keep their
// state and are not rendered again (like Next.js layouts). A route keeps one page instance across
// param changes (React Router semantics: it renders again with the new params) unless
// remount_on_params is set. Params are cumulative from the root down to the calling component's
// route (a layout does not see its children's params: use_matches does).
//
// Pages unmount when left. keep_alive keeps the route's page mounted but hidden (the hidden
// attribute) when left, with its state, and shows it again when it comes back, reusing its loader
// data when the path is the same. Hidden and leaving pages are frozen: they keep seeing the
// location, params and data they showed (their hooks do not follow the new location).
//
// History: an in-memory stack of entries (path, app state, key), at most
// RouterOptions::max_history (the oldest go first). back, forward and go(n) move in it; a push
// after going back drops the entries ahead. Each entry remembers the scroll offsets of the scroll
// containers registered with use_scroll_restoration in the pages that show (at most 4; hidden
// kept-alive pages and the pages left keep theirs): back and forward restore them once the page is
// laid out; new entries (push, replace) start at the top unless preserve_scroll, except in pages
// keep_alive shows again (as they were). RouterProvider handles Alt+Left / Alt+Right and the
// mouse's back and forward buttons (X1, X2, on release) at the window level (document listeners:
// they work whatever has focus), except while a text input (Input, TextArea, contenteditable) has
// focus, while a modal layer is open (Document::modal: a dialog over the pages; a button pressed
// while one is open does nothing on its release, even when the press closed it) or when a handler
// called prevent_default.
//
// Loaders run when a navigation starts, for the matches that are new (another route, another path
// for that route); matches that stay keep their data. A loader completes its Load at once
// (synchronous: the page shows in the same navigation) or later from the UI thread (workers hand
// results over with platform::post). Meanwhile the navigation is pending: the current page stays,
// use_navigation reports Loading, and the new page shows when every loader completed. When every
// pending route has a pending component, the navigation shows the new chain after the smallest
// pending_ms instead, with the pending component at the levels still loading; but a pending
// component never replaces a page that is mounted (other params of the route that shows, a
// kept-alive page): such a navigation waits for its data. Router::revalidate runs the loaders again:
// the pages stay (with their state) until they complete; while a navigation loads, it starts over
// with fresh loaders instead (React Router's semantics). A failed loader (reject) shows the error
// component of its route, or of the nearest ancestor that has one, or the router's. A newer
// navigation cancels the loads it does not need: their Load turns inactive, its on_cancel callback
// runs, later results are ignored. A loader may redirect while its navigation loads (the
// navigation goes there instead, without asking the blockers again: a push pushes the redirect's
// location; back and forward land on their entry, which becomes the redirect's location), or while
// its location shows and nothing loads (that location is replaced if the blockers let it). Other
// redirects are stale and ignored: loads of pages that do not show (kept alive, leaving) or of a
// location a navigation leaves.
//
// Blockers (use_blocker) stop navigations while their condition holds (unsaved changes): the
// blocker reports Blocked with the target, and proceed() or reset() resolves it. Only blockers in
// pages that show take part (not in pages hidden by keep_alive or leaving); a blocked navigation is
// dropped when another one goes through. Revalidations do not ask them, their redirects do.
//
// Transitions (OutletProps::transitions): the page being left stays mounted with data-state="closed"
// while its exit animation runs, then unmounts (or hides, for keep_alive); the entering page gets
// data-state="open". Style the wrapper with animation presets classes ("data-[state=open]:animate-in
// data-[state=closed]:animate-out fade-in-0 fade-out-0") and stack the pages (a grid container with
// "col-start-1 row-start-1" wrappers). While it fades, the leaving page paints above the entering
// one (opacity makes it a stacking context, as in CSS), so its wrapper is inert (the inert
// attribute, ui/events.h): the pointer passes through it to the entering page, it loses the focus
// and leaves the tab order, and assistive technology skips it. The slot's presence is ui/anim.h's
// use_presence: the page leaving stays mounted until the wrapper's exit animation or transitions end
// (end events, not a timer), and a page coming back during its exit opens again.
//
// Performance: no heap allocation in steady state (navigation buffers, match records, snapshots and
// loader data blocks are pooled, history entries keep paths up to 64 bytes inline; what loaders and
// pages allocate is theirs). Lifetime: the Router must outlive the UI that renders it (unmount
// first). One thread (the UI thread), like the tree.
#include "ui/anim.h"
#include "ui/tree.h"

namespace iw::ui {

struct Router;
struct Load;
struct LoaderArgs;

using PageFn = Node* (*)();
// Loads a route's data before it shows (see the top). Completes load now or later.
using LoaderFn = void (*)(const LoaderArgs& args, Load load);

// A node of the route table. Declare routes as constants (their address is their identity), parents
// before children. Fields in this order (designated initializers).
struct Route {
  const Route* parent = nullptr;  // null: a top-level route
  // Relative to the parent's path: "docs", "docs/:id", ":slug", "*", "files/*". A top-level path may
  // start with "/" ("/" is the root). Empty: a pathless layout (matches nothing by itself).
  Str path;
  bool index = false;          // matches the parent's path exactly (no path, no children)
  PageFn component = nullptr;  // the page or layout (layouts render an Outlet); null: an Outlet
  LoaderFn loader = nullptr;
  PageFn pending = nullptr;    // shown at this level while its loader runs (see Loaders)
  f32 pending_ms = 0;          // how long the current page stays before the pending component shows
  PageFn error = nullptr;      // error boundary: replaces this level when its or a child's loader failed
  bool keep_alive = false;     // stays mounted (hidden) when left
  bool remount_on_params = false;  // a new page instance for other params (keyed by its params)
  Str title;                   // breadcrumbs, window titles (use_matches)
  const void* handle = nullptr;  // app data for use_matches (React Router's handle)
};

namespace router_detail {
// Params of a route's full path (its ancestors' first), at compile time.
constexpr u32 path_param_count(const Route* r) {
  u32 n = 0;
  for (; r; r = r->parent) {
    Str p = r->path;
    for (usize i = 0; i < p.len(); i++) {
      bool start = i == 0 || p.ptr[i - 1] == '/';
      if (start && (p.ptr[i] == ':' || (p.ptr[i] == '*' && (i + 1 == p.len() || p.ptr[i + 1] == '/')))) n++;
    }
  }
  return n;
}
// Not defined: called when a params struct does not fit its route, so the compiler reports it.
void the_params_struct_needs_one_Str_field_per_path_param();
template<typename P> inline constexpr bool params_struct = IW_TRIVIAL_COPY(P) && sizeof(P) % sizeof(Str) == 0 &&
                                                           alignof(P) == alignof(Str) && sizeof(P) >= sizeof(Str);
}  // namespace router_detail

// A route whose path has params, typed by a struct of Str fields in the order the params appear in
// its full path (the ancestors' first; a splat is a field too):
//   struct FileParams { Str project; Str rest; };   // "projects/:project/files/*"
//   inline constexpr auto File = route<FileParams>({.parent = &Root, .path = "projects/:project/files/*", ...});
// route<P> checks at compile time that P has one field per param.
template<typename P> struct RouteOf : Route {};
template<typename P> consteval RouteOf<P> route(const Route& r) {
  static_assert(router_detail::params_struct<P>, "route params: a struct of Str fields");
  if (router_detail::path_param_count(&r) * sizeof(Str) != sizeof(P))
    router_detail::the_params_struct_needs_one_Str_field_per_path_param();
  return RouteOf<P>{r};
}

// ---- Locations and matches

struct RouteParam {
  Str name;   // without the colon; "*" for a splat
  Str value;  // the path segment (a splat: the rest of the path, slashes included)
};

struct Params {
  Slice<const RouteParam> list;  // in path order
  Str get(Str name) const;       // empty when absent
  Str operator[](Str name) const { return get(name); }
  u32 size() const { return (u32)list.len; }
  // The values as a typed params struct (fields in path order; missing ones empty).
  template<typename P> P as() const {
    static_assert(router_detail::params_struct<P>, "route params: a struct of Str fields");
    struct Values {
      Str v[sizeof(P) / sizeof(Str)];
    } out = {};
    for (usize i = 0; i < sizeof(P) / sizeof(Str) && i < list.len; i++) out.v[i] = list[i].value;
    return __builtin_bit_cast(P, out);
  }
};

enum class HistoryAction : u8 { Push, Replace, Pop };

struct Location {
  Str path;          // "/docs/42"
  u64 state = 0;     // NavigateOptions::state of the entry
  u32 key = 0;       // unique per history entry
  u32 index = 0;     // the entry's position in the history stack
  HistoryAction action = HistoryAction::Push;  // how it was reached
};

enum class LoadStatus : u8 { None, Pending, Done, Failed };

// One level of a matched chain: a route with what it matched. Views stay valid while the match is
// shown (or kept by a hidden or leaving page).
struct RouteMatch {
  const Route* route = nullptr;
  Str pathname;       // the path up to this route ("/docs/42"), a splat's rest included
  Str pathname_base;  // the same without the splat's rest
  Params params;      // cumulative: the root's down to this route's
  u32 depth = 0;
  LoadStatus status = LoadStatus::None;  // None: no loader
  Str error;          // Failed: the loader's message
  const void* data = nullptr;       // Done: the loader's value
  const void* data_type = nullptr;  // its type (detail::type_tag)
  template<typename T> const T* get() const { return data_type == detail::type_tag<T>() ? (const T*)data : nullptr; }
};

// ---- Loaders

struct LoaderArgs {
  Router* router;
  const Route* route;
  Params params;  // the route's cumulative params (views valid during the call: copy what async work needs)
  Str path;       // the location being loaded
  u64 state;      // its NavigateOptions::state
};

// Completes a loader. Trivially copyable: capture it in callbacks, hand it back to the UI thread
// (platform::post) from workers. UI thread only. Completing a load that was cancelled, superseded or
// completed already does nothing.
struct Load {
  Router* router = nullptr;
  u32 index = 0;
  u32 gen = 0;

  bool active() const;  // still wanted
  // Done with a value (moved into storage the match owns; destroyed when the match goes).
  template<typename T> void resolve(T value) const {
    void* p = begin_resolve(sizeof(T), alignof(T));
    if (!p) return;
    IW_NEW(p) T(move(value));
    end_resolve(detail::type_tag<T>(), IW_TRIVIAL_DTOR(T) ? nullptr : &detail::destroy<T>);
  }
  void resolve() const;              // done, no value
  void reject(Str message) const;    // failed: the error boundary shows (message copied)
  void redirect(Str to) const;       // go there instead (an absolute path, or relative to the route)
  // fn runs (UI thread) if the load is cancelled before completing: stop the work it started.
  void on_cancel(Fn<void()> fn) const;

  // Internal.
  void* begin_resolve(usize size, usize align) const;
  void end_resolve(const void* type, void (*dtor)(void*)) const;
};

// ---- Navigation

enum class Relative : u8 {
  Route,  // ".." goes up one route (React Router's default)
  Path,   // ".." goes up one path segment
};

struct NavigateOptions {
  bool replace = false;          // replace the current history entry instead of pushing one
  u64 state = 0;                 // the entry's state (Location::state)
  bool preserve_scroll = false;  // keep the scroll offsets (new entries start at the top otherwise)
  Relative relative = Relative::Route;
};

enum class NavigationState : u8 { Idle, Loading };

struct Navigation {
  NavigationState state = NavigationState::Idle;
  Str path;  // Loading: where the navigation goes
  HistoryAction action = HistoryAction::Push;
};

// use_navigate's result: navigates relative to the calling component's route (from the root outside
// the routes). Trivially copyable: capture it in callbacks. Compares by value, so it can be a
// dependency: use_effect(fn, nav) runs again only when the Navigator changes. Captured before its
// page rendered with other params, it resolves relative paths from its route's current match; once
// its page left, relative paths are ignored (a debug log; absolute paths, routes and history moves
// still go).
struct Navigator {
  Router* router = nullptr;
  u32 from_index = 0;  // the calling component's match (relative paths start there)
  u32 from_gen = 0;
  u32 from_route = 0;  // its route in the compiled table, + 1 (0: outside the routes)

  bool operator==(const Navigator&) const = default;
  void operator()(Str to, const NavigateOptions& o = {}) const;
  void operator()(const Route& r, const NavigateOptions& o = {}) const;
  template<typename P> void operator()(const RouteOf<P>& r, const P& params, const NavigateOptions& o = {}) const;
  void go(i32 delta) const;
  void back() const { go(-1); }
  void forward() const { go(1); }
};

// ---- Blockers

enum class BlockerState : u8 { Unblocked, Blocked };

struct BlockerArgs {
  const Location& current;
  Str next_path;
  HistoryAction action;
};

// use_blocker's result. Trivially copyable: capture it in callbacks. Compares by value (a dependency
// changes when the blocker blocks or lets go).
struct Blocker {
  Router* router = nullptr;
  u32 index = 0, gen = 0;  // the blocker's record
  BlockerState state = BlockerState::Unblocked;
  HistoryAction action = HistoryAction::Push;  // Blocked: the navigation's

  bool operator==(const Blocker&) const = default;
  Str next_path() const;  // Blocked: where the navigation was going
  void proceed() const;   // Blocked: the navigation goes on (the blockers are not asked again)
  void reset() const;     // Blocked: the navigation is dropped
};

// ---- The router

struct RouterOptions {
  Str initial = "/";       // the first location
  u64 initial_state = 0;
  u32 max_history = 100;   // history entries kept (the oldest go first)
  PageFn not_found = nullptr;  // what shows when no route matches (null: the root error boundary)
  PageFn error = nullptr;      // the root error boundary (null: a plain message)
};

namespace router_detail {
struct RouterState;
}

struct Router {
  template<usize N> explicit Router(const Route* const (&routes)[N], const RouterOptions& o = {})
      : Router(Slice<const Route* const>(routes, N), o) {}
  // Compiles the table (routes that do not fit are reported and left out) and goes to o.initial.
  Router(Slice<const Route* const> routes, const RouterOptions& o = {});
  ~Router();
  Router(const Router&) = delete;
  Router& operator=(const Router&) = delete;

  // Navigation from anywhere on the UI thread. Relative paths start at the current location's
  // deepest route.
  void navigate(Str to, const NavigateOptions& o = {});
  void navigate(const Route& r, const NavigateOptions& o = {});
  template<typename P> void navigate(const RouteOf<P>& r, const P& params, const NavigateOptions& o = {});
  void go(i32 delta);
  void back() { go(-1); }
  void forward() { go(1); }
  bool can_go(i32 delta) const;
  // Runs the loaders of the current matches again (data changed): the pages stay, with their state,
  // until they complete, then show the new data (no pending components; the blockers are asked only
  // when a loader redirects). Replaces the current entry, keeps the scroll offsets. While a
  // navigation loads, it starts over instead, every loader running again. From a loader or a
  // callback of the router: once that is done.
  void revalidate();

  const Location& location() const;
  Slice<const RouteMatch* const> matches() const;  // the current chain, root first
  Navigation navigation() const;
  u32 history_length() const;
  // Matches a path without navigating: the deepest route of its chain (null: none matches), and its
  // params (valid until the next call). Benchmarks and tests.
  const Route* match(Str path, Params* params = nullptr);

  // Internal.
  router_detail::RouterState* s_ = nullptr;
  void navigate_route(const Route& r, Slice<const Str> values, const NavigateOptions& o);
};

namespace router_detail {
// A params struct's values as an array (path order).
template<typename P> struct ParamValues {
  static_assert(params_struct<P>, "route params: a struct of Str fields");
  struct Values {
    Str v[sizeof(P) / sizeof(Str)];
  } values;
  explicit ParamValues(const P& p) : values(__builtin_bit_cast(Values, p)) {}
  Slice<const Str> slice() const { return Slice<const Str>(values.v, sizeof(P) / sizeof(Str)); }
};
Str format_href(const Route& r, Slice<const Str> values);
}  // namespace router_detail

template<typename P> void Router::navigate(const RouteOf<P>& r, const P& params, const NavigateOptions& o) {
  router_detail::ParamValues<P> v(params);
  navigate_route(r, v.slice(), o);
}

template<typename P> void Navigator::operator()(const RouteOf<P>& r, const P& params, const NavigateOptions& o) const {
  router_detail::ParamValues<P> v(params);
  if (router) router->navigate_route(r, v.slice(), o);
}

// The path of a route with its params filled in, in path order ("/docs/42"); false when a value is
// missing (the path is still written, with the param's name).
bool route_path(const Route& r, Slice<const Str> values, String* out);
// The same in the render region (for LinkProps::to).
Str href(const Route& r);
template<typename P> Str href(const RouteOf<P>& r, const P& params) {
  router_detail::ParamValues<P> v(params);
  return router_detail::format_href(r, v.slice());
}

// ---- Components

namespace router_detail {
struct ProviderProps {
  Router* router = nullptr;
  bool operator==(const ProviderProps&) const = default;
};
Node* ProviderView(const ProviderProps& p);
}  // namespace router_detail

// Renders router's routes from the root (the root Outlet), or children: an app shell around an
// Outlet. Provides the router to the hooks below, handles the back and forward keys and mouse
// buttons, restores scroll offsets.
template<typename... C> Node* RouterProvider(Router* router, C&&... children) {
  return component(router_detail::ProviderView, router_detail::ProviderProps{router}, forward<C>(children)...);
}

struct OutletProps {
  Str classes;               // of the element wrapping each page (empty: "contents", no box)
  bool transitions = false;  // the page being left stays while its exit animation runs (see the top)
  bool operator==(const OutletProps& o) const {
    return detail::same_view(classes, o.classes) && transitions == o.transitions;
  }
};

namespace router_detail {
Node* OutletView(const OutletProps& p);
}

// Where the matched child route's page shows (in a layout), or the top level (in an app shell).
inline Node* Outlet(const OutletProps& p = {}) { return component(router_detail::OutletView, p); }

struct LinkProps {
  Str to;                        // absolute ("/docs") or relative ("../settings") path...
  const Route* route = nullptr;  // ...or a route without params (typed ones: .to = href(route, params))
  Str classes;
  // Active only on the exact path (else also on the paths below it; "/" is active on itself only).
  bool end = false;
  bool replace = false;
  bool preserve_scroll = false;
  Relative relative = Relative::Route;
  u64 state = 0;
  bool operator==(const LinkProps& o) const {
    return detail::same_view(to, o.to) && route == o.route && detail::same_view(classes, o.classes) && end == o.end &&
           replace == o.replace && preserve_scroll == o.preserve_scroll && relative == o.relative && state == o.state;
  }
};

namespace router_detail {
Node* LinkView(const LinkProps& p);
}

// An anchor (Tag::A with href: focusable, Enter activates it) that navigates on click, unless a
// handler inside it called prevent_default (an action button in a link row). While its target is
// the current location (or above it, unless end) it carries data-active="true" (else "false",
// the component's data-[active=true]: variants) and aria-current="page". Only the links whose active state
// changes render again on a navigation. Relative targets resolve from the route the link is in.
template<typename... C> Node* Link(const LinkProps& p, C&&... children) {
  return component(router_detail::LinkView, p, forward<C>(children)...);
}

// A Link's behavior without its element, for components that render their own anchor (the registry's
// asChild links: BreadcrumbLink, SidebarMenuButton, NavigationMenuLink): the resolved target,
// whether it is active, and the click that navigates. The calling component renders again when the
// active state changes (not on every navigation), like a Link; LinkProps::classes are the caller's.
struct LinkBehavior {
  Str href;                   // the resolved target (absolute, in the render region)
  bool active = false;
  Fn<void(Event&)> on_click;  // navigates, unless a handler inside the link prevented the default
};
LinkBehavior use_link(const LinkProps& p, Site site = Site());
// Puts a link's behavior on an anchor node (Tag::A): href, data-active, aria-current="page" while
// active, and the click.
Node* link_anchor(Node* anchor, const LinkBehavior& b);

// ---- Hooks (inside components below RouterProvider)

struct RouteError {
  bool not_found = false;        // no route matched the path
  Str message;                   // the loader's reject message ("not found" for not_found)
  const Route* route = nullptr;  // whose loader failed
  Str path;                      // the location
};

Router* use_router(Site site = Site());
// The location the calling component shows (renders again when it changes).
const Location& use_location(Site site = Site());
// The calling component's route params (root down to its route).
Params use_params(Site site = Site());
template<typename P> P use_params(const RouteOf<P>&, Site site = Site()) { return use_params(site).as<P>(); }
// The calling component's match (null outside routes).
const RouteMatch* use_route(Site site = Site());
// The whole matched chain of the location the calling component shows, root first (breadcrumbs).
Slice<const RouteMatch* const> use_matches(Site site = Site());
Navigator use_navigate(Site site = Site());
// The pending navigation (Loading while loaders run before the new page shows).
Navigation use_navigation(Site site = Site());
// In an error component: what failed.
RouteError use_route_error(Site site = Site());
// Blocks navigations while when is true, or while should_block says so for the navigation (only
// while the calling component's page shows).
Blocker use_blocker(bool when, Site site = Site());
Blocker use_blocker_if(Fn<bool(const BlockerArgs&)> should_block, Site site = Site());
// A scroll container whose offsets are saved per history entry (put the ref on it): back and
// forward restore them, new entries start at the top (see History at the top: only the containers
// of pages that show take part). Each call site in a route is one container (its key in the
// entries).
Ref<Element*> use_scroll_restoration(Site site = Site());

namespace router_detail {
const RouteMatch* loader_match(const Route* route, Site site);
void wrong_loader_data(const RouteMatch* m);
}  // namespace router_detail

// The loader value of the calling component's route (or of route, an ancestor in its chain). A
// default T (and a debug log) when there is none of that type.
template<typename T> const T& use_loader_data(Site site = Site()) {
  const RouteMatch* m = router_detail::loader_match(nullptr, site);
  if (const T* v = m ? m->get<T>() : nullptr) return *v;
  router_detail::wrong_loader_data(m);
  return detail::dead_value<T>();
}
template<typename T> const T& use_loader_data(const Route& route, Site site = Site()) {
  const RouteMatch* m = router_detail::loader_match(&route, site);
  if (const T* v = m ? m->get<T>() : nullptr) return *v;
  router_detail::wrong_loader_data(m);
  return detail::dead_value<T>();
}

}  // namespace iw::ui
