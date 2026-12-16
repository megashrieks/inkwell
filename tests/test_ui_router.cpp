// ui/router: matching and ranking, params and splats, relative navigation, nested layouts that keep
// their state, keep-alive pages, history with scroll restoration, blockers, loaders (pending,
// fallbacks, errors, cancellation, redirects), links, the window-level back and forward keys and
// mouse buttons, route transitions, and benchmarks (numbers print with -v).
#include "test.h"
#include "ui/overlay.h"
#include "ui/router.h"
#include "ui/testing.h"

#include <stdio.h>

namespace iw::ui::test_router {

using platform::Key;
using platform::MouseButton;
using testing::Role;
using testing::Screen;

static void route_errors(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

inline Node* Blank() { return div(""); }

// ---------------------------------------------------------------------------------------------
// Matching

namespace mt {
inline constexpr Route Root = {.path = "/", .component = Blank};
inline constexpr Route Home = {.parent = &Root, .index = true, .component = Blank};
inline constexpr Route Docs = {.parent = &Root, .path = "docs", .component = Blank};
inline constexpr Route DocsIndex = {.parent = &Docs, .index = true, .component = Blank};
inline constexpr Route DocsNew = {.parent = &Docs, .path = "new", .component = Blank};
struct DocParams {
  Str id;
};
inline constexpr auto Doc = route<DocParams>({.parent = &Docs, .path = ":id", .component = Blank});
inline constexpr auto DocEdit = route<DocParams>({.parent = &Docs, .path = ":id/edit", .component = Blank});
inline constexpr Route DocsRest = {.parent = &Docs, .path = "*", .component = Blank};
inline constexpr Route Auth = {.parent = &Root, .component = Blank};  // a pathless layout
inline constexpr Route Login = {.parent = &Auth, .path = "login", .component = Blank};
struct ProjectParams {
  Str project;
};
inline constexpr auto Project = route<ProjectParams>({.parent = &Root, .path = "projects/:project", .component = Blank});
struct TaskParams {
  Str project;
  Str task;
};
inline constexpr auto Task = route<TaskParams>({.parent = &Project, .path = ":task", .component = Blank});
struct FileParams {
  Str project;
  Str rest;
};
inline constexpr auto Files = route<FileParams>({.parent = &Project, .path = "files/*", .component = Blank});
inline constexpr Route Missing = {.parent = &Root, .path = "*", .component = Blank};
inline constexpr const Route* kTable[] = {&Root, &Home,  &Docs,    &DocsIndex, &DocsNew, &Doc,   &DocEdit,
                                          &DocsRest, &Auth, &Login, &Project, &Task,  &Files, &Missing};
}  // namespace mt

static_assert(router_detail::path_param_count(&mt::Files) == 2, "params of a full path, the splat included");

TEST(ui_router_matching_and_ranking) {
  Router r(mt::kTable);
  Params p;
  EXPECT(r.match("/", &p) == &mt::Home);  // an index route beats its parent
  EXPECT(r.match("/docs") == &mt::DocsIndex);
  EXPECT(r.match("/docs/new") == &mt::DocsNew);  // static beats :param
  EXPECT(r.match("/docs/42", &p) == &mt::Doc);
  EXPECT_EQ(p.get("id"), "42");
  EXPECT(r.match("/docs/42/edit") == &mt::DocEdit);
  EXPECT(r.match("/docs/42/other/deeper", &p) == &mt::DocsRest);  // :id has no "other": back to the splat
  EXPECT_EQ(p.get("*"), "42/other/deeper");
  EXPECT(r.match("/login") == &mt::Login);  // through the pathless layout
  EXPECT(r.match("/projects/p1/files/a/b.txt", &p) == &mt::Files);
  EXPECT_EQ(p.get("project"), "p1");
  EXPECT_EQ(p.get("*"), "a/b.txt");
  EXPECT(r.match("/projects/p1/files", &p) == &mt::Files);  // a splat matches nothing too
  EXPECT_EQ(p.get("*"), "");
  EXPECT(r.match("/projects/p1/7", &p) == &mt::Task);
  EXPECT_EQ(p.size(), 2);
  mt::FileParams typed = p.as<mt::FileParams>();
  EXPECT_EQ(typed.project, "p1");
  EXPECT_EQ(typed.rest, "7");
  EXPECT(r.match("/projects/p1") == &mt::Project);
  EXPECT(r.match("//docs//42/", &p) == &mt::Doc);  // empty segments do not count
  EXPECT_EQ(p.get("id"), "42");
  EXPECT(r.match("/Docs") == &mt::Missing);  // case-sensitive: the root splat
  EXPECT(r.match("/nothing/here", &p) == &mt::Missing);
  EXPECT_EQ(p.get("*"), "nothing/here");
}

// Index routes below a splat route end where it does: they beat it (and the layouts between).
namespace sp {
inline constexpr Route Root = {.path = "/", .component = Blank};
inline constexpr Route Files = {.parent = &Root, .path = "files/*", .component = Blank};
inline constexpr Route Browser = {.parent = &Files, .index = true, .component = Blank};
inline constexpr Route Notes = {.parent = &Root, .path = "notes/*", .component = Blank};
inline constexpr Route Frame = {.parent = &Notes, .component = Blank};  // a pathless layout
inline constexpr Route Viewer = {.parent = &Frame, .index = true, .component = Blank};
inline constexpr Route Plain = {.parent = &Root, .path = "plain/*", .component = Blank};
inline constexpr const Route* kTable[] = {&Root, &Files, &Browser, &Notes, &Frame, &Viewer, &Plain};
}  // namespace sp

TEST(ui_router_index_routes_below_a_splat) {
  Router r(sp::kTable);
  Params p;
  EXPECT(r.match("/files/a/b.txt", &p) == &sp::Browser);
  EXPECT_EQ(p.get("*"), "a/b.txt");
  EXPECT(r.match("/files") == &sp::Browser);
  EXPECT(r.match("/notes/x", &p) == &sp::Viewer);
  EXPECT_EQ(p.get("*"), "x");
  EXPECT(r.match("/plain/y") == &sp::Plain);
  r.navigate("/notes/2024/june");
  Slice<const RouteMatch* const> ms = r.matches();
  REQUIRE_EQ(ms.len, 4);
  EXPECT(ms[1]->route == &sp::Notes && ms[2]->route == &sp::Frame && ms[3]->route == &sp::Viewer);
  EXPECT_EQ(ms[3]->params.get("*"), "2024/june");
  EXPECT_EQ(ms[3]->pathname_base, "/notes");
}

// The chain of a location: cumulative params, pathnames, depths.
TEST(ui_router_chains_and_params) {
  Router r(mt::kTable, {.initial = "/projects/p1/7"});
  Slice<const RouteMatch* const> ms = r.matches();
  REQUIRE_EQ(ms.len, 3);
  EXPECT(ms[0]->route == &mt::Root && ms[1]->route == &mt::Project && ms[2]->route == &mt::Task);
  EXPECT_EQ(ms[0]->pathname, "/");
  EXPECT_EQ(ms[1]->pathname, "/projects/p1");
  EXPECT_EQ(ms[2]->pathname, "/projects/p1/7");
  EXPECT_EQ(ms[1]->params.size(), 1);  // a layout sees its own params and its ancestors'
  EXPECT_EQ(ms[2]->params.size(), 2);
  EXPECT_EQ(ms[2]->params.get("project"), "p1");
  EXPECT_EQ(ms[2]->params.get("task"), "7");
  EXPECT_EQ(ms[2]->depth, 2);
  EXPECT_EQ(r.location().path, "/projects/p1/7");
  r.navigate("/projects/p1/files/src/main.cpp");
  ms = r.matches();
  REQUIRE_EQ(ms.len, 3);
  EXPECT_EQ(ms[2]->pathname, "/projects/p1/files/src/main.cpp");
  EXPECT_EQ(ms[2]->pathname_base, "/projects/p1/files");
  EXPECT_EQ(ms[2]->params.get("*"), "src/main.cpp");
  r.navigate("/login");
  ms = r.matches();
  REQUIRE_EQ(ms.len, 3);  // the pathless layout is a level
  EXPECT(ms[1]->route == &mt::Auth && ms[1]->pathname == Str("/"));
  // Typed navigation formats the path.
  r.navigate(mt::Task, {.project = "p2", .task = "9"});
  EXPECT_EQ(r.location().path, "/projects/p2/9");
  String path;
  EXPECT(route_path(mt::Files, Slice<const Str>(), &path) == false);  // :project missing
  Str values[] = {"p3", "docs/readme.md"};
  EXPECT(route_path(mt::Files, Slice<const Str>(values, 2), &path));
  EXPECT_EQ(path.str(), "/projects/p3/files/docs/readme.md");
  EXPECT(route_path(mt::DocsIndex, {}, &path));
  EXPECT_EQ(path.str(), "/docs");
  r.navigate("/unknown/place");
  EXPECT(r.matches().len == 2 && r.matches()[1]->route == &mt::Missing);
}

// ---------------------------------------------------------------------------------------------
// Rendering: layouts, outlets, links

struct AppProps {
  Router* router = nullptr;
  bool operator==(const AppProps&) const = default;
};

Node* App(const AppProps& p) { return RouterProvider(p.router); }

static u32 g_shell_renders = 0, g_docs_renders = 0, g_doc_renders = 0, g_doc_mounts = 0, g_doc_unmounts = 0;

Node* Shell();
Node* DocsLayout();
Node* DocPage();
Node* HomePage() { return el(Tag::H1, "", "Home"); }
Node* AboutPage() {
  StateHandle<i32> n = use_state(0);
  return el(Tag::Button, "", fmt("About %d", n.get()))->on_click([n] { n.set(n.get() + 1); });
}
Node* SettingsPage() {
  StateHandle<i32> n = use_state(0);
  return el(Tag::Button, "", fmt("Settings %d", n.get()))->on_click([n] { n.set(n.get() + 1); });
}
static u32 g_item_mounts = 0;
Node* ItemPage() {
  use_effect([] { g_item_mounts++; });
  Str id = use_params().get("id");
  return el(Tag::H1, "", fmt("Item %.*s", (int)id.len(), id.ptr));
}

namespace pg {
inline constexpr Route Root = {.path = "/", .component = Shell, .title = "Home"};
inline constexpr Route Home = {.parent = &Root, .index = true, .component = HomePage};
inline constexpr Route Docs = {.parent = &Root, .path = "docs", .component = DocsLayout, .title = "Docs"};
inline constexpr Route DocsHome = {.parent = &Docs, .index = true, .component = Blank};
struct DocParams {
  Str id;
};
inline constexpr auto Doc = route<DocParams>({.parent = &Docs, .path = ":id", .component = DocPage, .title = "Doc"});
inline constexpr Route About = {.parent = &Root, .path = "about", .component = AboutPage};
inline constexpr Route Settings = {.parent = &Root, .path = "settings", .component = SettingsPage, .keep_alive = true};
inline constexpr Route Item = {.parent = &Root, .path = "items/:id", .component = ItemPage, .remount_on_params = true};
inline constexpr const Route* kTable[] = {&Root, &Home, &Docs, &DocsHome, &Doc, &About, &Settings, &Item};
}  // namespace pg

Node* Shell() {
  g_shell_renders++;
  StateHandle<i32> clicks = use_state(0);
  return div("flex h-screen",
                el(Tag::Nav, "flex w-40 flex-col", Link({.to = "/", .end = true}, "Home"),
                      Link({.to = "/docs"}, "Docs"), Link({.to = href(pg::Doc, {.id = "1"})}, "Doc 1"),
                      Link({.route = &pg::About}, "About"), Link({.to = "settings"}, "Settings"),
                      // An action inside a link row: it takes the click (prevent_default), the link stays.
                      Link({.to = "/items/9"}, "Item 9 ",
                           el(Tag::Span, "", "Pin")->test_id("pin")->on_click([](Event& e) { e.prevent_default(); })),
                      el(Tag::Button, "", fmt("Shell %d", clicks.get()))->on_click([clicks] { clicks.set(clicks.get() + 1); })),
                el(Tag::Main, "flex-1 overflow-auto", Outlet())->test_id("main")->ref(use_scroll_restoration()));
}

Node* DocsLayout() {
  g_docs_renders++;
  StateHandle<i32> n = use_state(0);
  return div("flex flex-col", el(Tag::Button, "", fmt("Docs %d", n.get()))->on_click([n] { n.set(n.get() + 1); }),
                Outlet());
}

Node* DocPage() {
  g_doc_renders++;
  use_effect([] {
    g_doc_mounts++;
    return [] { g_doc_unmounts++; };
  });
  pg::DocParams p = use_params(pg::Doc);
  return el(Tag::H1, "", fmt("Doc %.*s", (int)p.id.len(), p.id.ptr));
}

Element* link(Screen& s, Str name) { return s.get_by_role(Role::Link, name); }
Str active_of(Element* el) {
  const Attr* a = el ? find_attr(el, "data-active") : nullptr;
  return a ? a->value : Str("?");
}

TEST(ui_router_layouts_keep_state_and_only_the_changed_chain_renders) {
  Router router(pg::kTable);
  Screen s;
  route_errors(s);
  g_shell_renders = g_docs_renders = g_doc_renders = g_doc_mounts = g_doc_unmounts = 0;
  s.mount(App, AppProps{&router});
  EXPECT(s.get_by_role(Role::Heading, "Home"));
  s.click(link(s, "Doc 1"));
  EXPECT_EQ(router.location().path, "/docs/1");
  EXPECT(s.get_by_role(Role::Heading, "Doc 1"));
  EXPECT_EQ(g_doc_mounts, 1);
  s.click(s.get_by_role(Role::Button, "Shell 0"));
  s.click(s.get_by_role(Role::Button, "Docs 0"));
  u32 shell = g_shell_renders, docs = g_docs_renders, doc = g_doc_renders;
  // Other params, same route: the page renders again with them (one instance); the layouts above
  // neither render nor lose their state.
  router.navigate(pg::Doc, {.id = "2"});
  s.act();
  EXPECT(s.get_by_role(Role::Heading, "Doc 2"));
  EXPECT_EQ(g_shell_renders, shell);
  EXPECT_EQ(g_docs_renders, docs);
  EXPECT_EQ(g_doc_renders, doc + 1);
  EXPECT_EQ(g_doc_mounts, 1);
  EXPECT(s.get_by_role(Role::Button, "Shell 1") && s.get_by_role(Role::Button, "Docs 1"));
  // Elsewhere: the docs layout and its page unmount; the shell stays.
  s.click(link(s, "About"));
  EXPECT_EQ(router.location().path, "/about");
  EXPECT_EQ(g_doc_unmounts, 1);
  EXPECT(!s.query_by_role(Role::Button, "Docs 1"));
  EXPECT(s.get_by_role(Role::Button, "Shell 1"));
  EXPECT_EQ(g_shell_renders, shell);
  // Back in: a fresh docs layout.
  router.navigate("/docs/3");
  s.act();
  EXPECT(s.get_by_role(Role::Button, "Docs 0") && s.get_by_role(Role::Heading, "Doc 3"));
  EXPECT_EQ(g_doc_mounts, 2);
  // remount_on_params: other params, another page instance.
  g_item_mounts = 0;
  router.navigate("/items/1");
  s.act();
  EXPECT(s.get_by_role(Role::Heading, "Item 1"));
  router.navigate("/items/2");
  s.act();
  EXPECT(s.get_by_role(Role::Heading, "Item 2"));
  EXPECT_EQ(g_item_mounts, 2);
}

TEST(ui_router_keep_alive_pages_keep_their_state) {
  Router router(pg::kTable);
  Screen s;
  route_errors(s);
  s.mount(App, AppProps{&router});
  s.click(link(s, "Settings"));
  s.click(s.get_by_role(Role::Button, "Settings 0"));
  s.click(s.get_by_role(Role::Button, "Settings 1"));
  s.click(link(s, "About"));
  s.click(s.get_by_role(Role::Button, "About 0"));
  // Left: About unmounts, Settings stays mounted, hidden.
  Element* kept = s.get_by_text("Settings 2");
  REQUIRE(kept);
  EXPECT(find_attr(kept->parent, "hidden") != nullptr);
  EXPECT(!s.query_by_role(Role::Button, "Settings 2"));  // hidden: not accessible
  s.click(link(s, "Home"));
  EXPECT(!s.query_by_text("About 1"));
  s.click(link(s, "Settings"));
  Element* back = s.get_by_role(Role::Button, "Settings 2");
  EXPECT(back == kept);  // the same element: never unmounted
  EXPECT(find_attr(back->parent, "hidden") == nullptr);
  s.click(link(s, "About"));
  EXPECT(s.get_by_role(Role::Button, "About 0"));  // a new About
}

TEST(ui_router_links_are_active_for_their_location) {
  Router router(pg::kTable);
  Screen s;
  route_errors(s);
  s.mount(App, AppProps{&router});
  Element* home = link(s, "Home");
  Element* docs = link(s, "Docs");
  Element* doc1 = link(s, "Doc 1");
  EXPECT_EQ(find_attr(doc1, "href")->value, "/docs/1");
  EXPECT_EQ(find_attr(link(s, "About"), "href")->value, "/about");
  EXPECT_EQ(find_attr(link(s, "Settings"), "href")->value, "/settings");  // relative to the root route
  EXPECT_EQ(active_of(home), "true");
  EXPECT_EQ(find_attr(home, "aria-current")->value, "page");
  EXPECT_EQ(active_of(docs), "false");
  s.click(doc1);
  EXPECT_EQ(active_of(home), "false");  // "/" with end: the exact path only
  EXPECT(find_attr(home, "aria-current") == nullptr);
  EXPECT_EQ(active_of(docs), "true");   // above the location
  EXPECT_EQ(active_of(doc1), "true");
  // Keyboard: a focused link follows Enter.
  s.focus(link(s, "About"));
  s.key(Key::Enter);
  EXPECT_EQ(router.location().path, "/about");
  EXPECT_EQ(active_of(link(s, "About")), "true");
  EXPECT_EQ(active_of(docs), "false");
  // Clicking the current location again replaces it.
  u32 n = router.history_length();
  s.click(link(s, "About"));
  EXPECT_EQ(router.history_length(), n);
  // A handler inside a link that prevents the default keeps it from navigating.
  s.click(s.get_by_test_id("pin"));
  EXPECT_EQ(router.location().path, "/about");
  s.focus(link(s, "Item 9 Pin"));
  s.key(Key::Enter);
  EXPECT_EQ(router.location().path, "/items/9");
}

// ---------------------------------------------------------------------------------------------
// History, scroll restoration, back and forward keys and buttons

Node* TallPage() {
  const RouteMatch* m = use_route();
  Str name = m ? m->route->title : Str();
  return div("flex flex-col", el(Tag::H1, "h-10", name),
                repeat(60, [&](u32 i) { return div("h-10", fmt("Row %u", i))->key(i); }));
}

Node* HistoryShell() {
  return div("flex h-screen flex-col",
                el(Tag::Header, "flex h-12 shrink-0 gap-2",
                      el(Tag::Input, "w-40")->placeholder("Search"),
                      el(Tag::Button, "", "Keeps keys")->on_key_down([](Event& e) {
                        if (e.key == Key::Left) e.prevent_default();
                      })),
                el(Tag::Main, "min-h-0 flex-1 overflow-auto", Outlet())->test_id("main")->ref(use_scroll_restoration()));
}

namespace hs {
inline constexpr Route Root = {.path = "/", .component = HistoryShell};
inline constexpr Route A = {.parent = &Root, .path = "a", .component = TallPage, .title = "Page A"};
inline constexpr Route B = {.parent = &Root, .path = "b", .component = TallPage, .title = "Page B"};
inline constexpr Route C = {.parent = &Root, .path = "c", .component = TallPage, .title = "Page C"};
inline constexpr const Route* kTable[] = {&Root, &A, &B, &C};
}  // namespace hs

TEST(ui_router_history_restores_scroll_positions) {
  Router router(hs::kTable, {.initial = "/a"});
  Screen s;
  route_errors(s);
  s.mount(App, AppProps{&router});
  Element* main = s.get_by_test_id("main");
  REQUIRE(main);
  EXPECT(scroll_max(main).y > 1000);
  scroll_to(main, {0, 500});
  s.act();
  router.navigate("/b", {.state = 42});
  s.act();
  EXPECT(s.get_by_role(Role::Heading, "Page B"));
  EXPECT_EQ(main->scroll().y, 0);  // a new entry starts at the top
  EXPECT_EQ(router.location().state, 42);
  scroll_to(main, {0, 300});
  s.act();
  router.back();
  s.act();
  EXPECT_EQ(router.location().path, "/a");
  EXPECT_EQ(router.location().action, HistoryAction::Pop);
  EXPECT_EQ(main->scroll().y, 500);
  router.forward();
  s.act();
  EXPECT_EQ(router.location().path, "/b");
  EXPECT_EQ(router.location().state, 42);  // the entry's state comes back with it
  EXPECT_EQ(main->scroll().y, 300);
  router.navigate("/c", {.preserve_scroll = true});
  s.act();
  EXPECT_EQ(main->scroll().y, 300);
  router.navigate("/a");
  s.act();
  EXPECT_EQ(main->scroll().y, 0);
  EXPECT_EQ(router.history_length(), 4);
  EXPECT(router.can_go(-3) && !router.can_go(-4) && !router.can_go(1));
  router.go(-2);  // /b
  s.act();
  EXPECT_EQ(router.location().path, "/b");
  EXPECT_EQ(main->scroll().y, 300);
  router.navigate("/c");  // drops the entries ahead
  s.act();
  EXPECT_EQ(router.history_length(), 3);
  EXPECT(!router.can_go(1));
  router.navigate("/a", {.replace = true});
  s.act();
  EXPECT_EQ(router.history_length(), 3);
  router.back();
  s.act();
  EXPECT_EQ(router.location().path, "/b");
}

TEST(ui_router_history_is_bounded) {
  Router router(hs::kTable, {.initial = "/a", .max_history = 3});
  router.navigate("/b");
  router.navigate("/c");
  router.navigate("/a");
  router.navigate("/b");
  EXPECT_EQ(router.history_length(), 3);  // the oldest went
  router.go(-2);
  EXPECT_EQ(router.location().path, "/c");
  EXPECT(!router.can_go(-1));
  router.back();  // nothing older
  EXPECT_EQ(router.location().path, "/c");
}

TEST(ui_router_back_and_forward_keys_and_mouse_buttons) {
  Router router(hs::kTable, {.initial = "/a"});
  Screen s;
  route_errors(s);
  s.mount(App, AppProps{&router});
  router.navigate("/b");
  router.navigate("/c");
  s.act();
  s.key(Key::Left, platform::ModAlt);  // nothing focused: the root gets it, the document listener acts
  EXPECT_EQ(router.location().path, "/b");
  s.key(Key::Left, platform::ModAlt);
  EXPECT_EQ(router.location().path, "/a");
  s.key(Key::Right, platform::ModAlt);
  EXPECT_EQ(router.location().path, "/b");
  s.key(Key::Left, platform::ModAlt | platform::ModCtrl);  // another chord
  EXPECT_EQ(router.location().path, "/b");
  // The mouse's back and forward buttons, wherever the pointer is.
  Element* row = s.get_by_text("Row 3");
  s.press(row, MouseButton::X1);
  EXPECT_EQ(router.location().path, "/a");
  s.press(s.get_by_text("Row 5"), MouseButton::X2);
  EXPECT_EQ(router.location().path, "/b");
  // A focused text input keeps Alt+Left and Alt+Right (word movement on macOS).
  s.click(s.get_by_placeholder("Search"));
  s.key(Key::Left, platform::ModAlt);
  EXPECT_EQ(router.location().path, "/b");
  // So does a handler that prevents the default.
  s.focus(s.get_by_role(Role::Button, "Keeps keys"));
  s.key(Key::Left, platform::ModAlt);
  EXPECT_EQ(router.location().path, "/b");
  s.blur();
  s.key(Key::Left, platform::ModAlt);
  EXPECT_EQ(router.location().path, "/a");
}

// A shell whose button opens a modal dialog over the pages.
Node* ModalShell() {
  StateHandle<bool> open = use_state(false);
  return div("flex h-screen flex-col",
                el(Tag::Button, "h-8 w-28 shrink-0", "Open dialog")->on_click([open] { open.set(true); }),
                el(Tag::Main, "min-h-0 flex-1 overflow-auto", Outlet()),
                !open.get() ? nullptr
                            : overlay::Modal({.layer = {.on_dismiss = [open] { open.set(false); }}},
                                             div("fixed top-[100px] left-[100px] h-[200px] w-[300px] bg-background",
                                                    el(Tag::Button, "h-8", "Inside"))
                                                 ->role("dialog")
                                                 ->aria("label", "Settings")));
}

namespace md {
inline constexpr Route Root = {.path = "/", .component = ModalShell};
inline constexpr Route A = {.parent = &Root, .path = "a", .component = TallPage, .title = "Page A"};
inline constexpr Route B = {.parent = &Root, .path = "b", .component = TallPage, .title = "Page B"};
inline constexpr const Route* kTable[] = {&Root, &A, &B};
}  // namespace md

// While a modal layer is open (a dialog: Document::modal), the back and forward keys and mouse
// buttons wait: the dialog has the keyboard and the pointer. Once it closes they work again.
TEST(ui_router_back_and_forward_wait_for_a_modal_layer) {
  Router router(md::kTable, {.initial = "/a"});
  Screen s;
  route_errors(s);
  s.mount(App, AppProps{&router});
  router.navigate("/b");
  s.act();
  s.click(s.get_by_role(Role::Button, "Open dialog"));
  REQUIRE(s.query_by_role(Role::Dialog, "Settings"));
  REQUIRE(s.doc.modal != nullptr);
  Element* inside = s.get_by_role(Role::Button, "Inside");
  REQUIRE(s.doc.focus == inside);
  s.key(Key::Left, platform::ModAlt);
  EXPECT_EQ(router.location().path, "/b");
  s.press(inside, MouseButton::X1);
  EXPECT_EQ(router.location().path, "/b");
  EXPECT(s.query_by_role(Role::Dialog, "Settings") != nullptr);
  s.key(Key::Escape);
  REQUIRE(!s.query_by_role(Role::Dialog, "Settings"));
  EXPECT(s.doc.modal == nullptr);
  s.key(Key::Left, platform::ModAlt);
  EXPECT_EQ(router.location().path, "/a");
  s.press(s.get_by_text("Row 3"), MouseButton::X2);
  EXPECT_EQ(router.location().path, "/b");
}

// A back or forward button pressed while a modal layer is open does nothing on its release, even
// when the press closed the layer (a press on a dialog's backdrop dismisses it). One pressed with no
// modal layer open goes back or forward on its release.
TEST(ui_router_back_and_forward_pressed_under_a_modal_layer) {
  Router router(md::kTable, {.initial = "/a"});
  Screen s;
  route_errors(s);
  s.mount(App, AppProps{&router});
  router.navigate("/b");
  s.act();
  const V2 backdrop = {700, 600};  // outside the dialog
  struct Step {
    MouseButton button;
    Str stays, goes;  // the path after the release under the dialog, then after a press without it
  };
  const Step steps[] = {{MouseButton::X1, "/b", "/a"}, {MouseButton::X2, "/a", "/b"}};
  for (const Step& st : steps) {
    s.click(s.get_by_role(Role::Button, "Open dialog"));
    REQUIRE(s.doc.modal != nullptr);
    s.pointer_down(backdrop, st.button);
    REQUIRE(!s.query_by_role(Role::Dialog, "Settings"));  // dismissed on the press
    REQUIRE(s.doc.modal == nullptr);
    s.pointer_up(backdrop, st.button);
    EXPECT_EQ(router.location().path, st.stays);
    s.pointer_down(backdrop, st.button);
    EXPECT_EQ(router.location().path, st.stays);  // on the release
    s.pointer_up(backdrop, st.button);
    EXPECT_EQ(router.location().path, st.goes);
  }
}

// Kept-alive pages with a scroll container of their own (each its own use_scroll_restoration).
Node* kept_scroller(Ref<Element*> container) {
  const RouteMatch* m = use_route();
  Str name = m ? m->route->title : Str();
  return div("h-40 overflow-auto",
                repeat(30, [&](u32 i) { return div("h-10", fmt("%.*s row %u", (int)name.len(), name.ptr, i))->key(i); }))
      ->test_id(name)
      ->ref(container);
}
Node* KeptScrollA() { return kept_scroller(use_scroll_restoration()); }
Node* KeptScrollB() { return kept_scroller(use_scroll_restoration()); }
Node* KeptScrollC() { return kept_scroller(use_scroll_restoration()); }
Node* ArticlePage() {
  return div("h-40 overflow-auto", repeat(30, [&](u32 i) { return div("h-10", fmt("Paragraph %u", i))->key(i); }))
      ->test_id("article")
      ->ref(use_scroll_restoration());
}

namespace ks {
inline constexpr Route Root = {.path = "/", .component = HistoryShell};  // a container of its own too
inline constexpr Route A = {.parent = &Root, .path = "a", .component = KeptScrollA, .keep_alive = true, .title = "kept-a"};
inline constexpr Route B = {.parent = &Root, .path = "b", .component = KeptScrollB, .keep_alive = true, .title = "kept-b"};
inline constexpr Route C = {.parent = &Root, .path = "c", .component = KeptScrollC, .keep_alive = true, .title = "kept-c"};
inline constexpr Route Article = {.parent = &Root, .path = "article", .component = ArticlePage};
inline constexpr Route X = {.parent = &Root, .path = "x", .component = TallPage, .title = "Page X"};
inline constexpr const Route* kTable[] = {&Root, &A, &B, &C, &Article, &X};
}  // namespace ks

// Only the containers of pages that show are saved and restored: hidden kept-alive pages neither
// take the entries' places nor scroll back to the top on new entries.
TEST(ui_router_scroll_restoration_follows_the_pages_that_show) {
  Router router(ks::kTable, {.initial = "/x"});
  Screen s;
  route_errors(s);
  s.mount(App, AppProps{&router});
  router.navigate("/a");
  s.act();
  Element* a = s.get_by_test_id("kept-a");
  REQUIRE(a);
  scroll_to(a, {0, 150});
  s.act();
  router.navigate("/b");
  s.act();
  router.navigate("/c");
  s.act();
  router.navigate("/article");
  s.act();
  scroll_to(s.get_by_test_id("article"), {0, 400});
  s.act();
  router.navigate("/x");
  s.act();
  router.back();
  s.act();
  EXPECT_EQ(router.location().path, "/article");
  EXPECT_EQ(s.get_by_test_id("article")->scroll().y, 400);  // three kept pages hidden meanwhile
  EXPECT_EQ(a->scroll().y, 150);                            // hidden: the new entries left it alone
  // A kept page shown again by a new entry is as it was.
  router.navigate("/a");
  s.act();
  EXPECT(s.get_by_test_id("kept-a") == a);
  EXPECT_EQ(a->scroll().y, 150);
}

// ---------------------------------------------------------------------------------------------
// Blockers

Node* EditorPage() {
  StateHandle<bool> dirty = use_state(false);
  Blocker b = use_blocker(dirty.get());
  Str next = b.next_path();
  return div("flex flex-col", el(Tag::H1, "", dirty.get() ? Str("Editor (unsaved)") : Str("Editor")),
                el(Tag::Button, "", "Type")->on_click([dirty] { dirty.set(true); }),
                el(Tag::Button, "", "Save")->on_click([dirty] { dirty.set(false); }),
                b.state == BlockerState::Blocked
                    ? div("", txt("", fmt("Leave for %.*s?", (int)next.len(), next.ptr)),
                             el(Tag::Button, "", "Stay")->on_click([b] { b.reset(); }),
                             el(Tag::Button, "", "Leave")->on_click([b] { b.proceed(); }))
                    : nullptr);
}

Node* GuardedPage() {
  Blocker b = use_blocker_if([](const BlockerArgs& a) { return a.next_path == Str("/c"); });
  return div("", el(Tag::H1, "", "Guarded"),
                b.state == BlockerState::Blocked ? el(Tag::Button, "", "Go anyway")->on_click([b] { b.proceed(); })
                                                 : nullptr);
}

// A layout with a blocker of its own (it never leaves).
Node* BlockerShell() {
  Blocker b = use_blocker_if([](const BlockerArgs& a) { return a.next_path == Str("/locked"); });
  Str next = b.next_path();
  return div("flex h-screen flex-col",
                b.state == BlockerState::Blocked ? el(Tag::P, "", fmt("Shell blocked %.*s", (int)next.len(), next.ptr))
                                                 : nullptr,
                el(Tag::Main, "min-h-0 flex-1 overflow-auto", Outlet()));
}

namespace bk {
inline constexpr Route Root = {.path = "/", .component = BlockerShell};
inline constexpr Route A = {.parent = &Root, .path = "a", .component = TallPage, .title = "Page A"};
inline constexpr Route C = {.parent = &Root, .path = "c", .component = TallPage, .title = "Page C"};
inline constexpr Route Editor = {.parent = &Root, .path = "editor", .component = EditorPage};
inline constexpr Route Guarded = {.parent = &Root, .path = "guarded", .component = GuardedPage};
inline constexpr Route Notes = {.parent = &Root, .path = "notes", .component = EditorPage, .keep_alive = true};
inline constexpr Route Locked = {.parent = &Root, .path = "locked", .component = TallPage, .title = "Locked"};
inline constexpr const Route* kTable[] = {&Root, &A, &C, &Editor, &Guarded, &Notes, &Locked};
}  // namespace bk

TEST(ui_router_blockers_hold_navigations) {
  Router router(bk::kTable, {.initial = "/a"});
  Screen s;
  route_errors(s);
  s.mount(App, AppProps{&router});
  router.navigate("/editor");
  s.act();
  router.navigate("/c");  // clean: nothing blocks
  s.act();
  EXPECT_EQ(router.location().path, "/c");
  router.back();
  s.act();
  s.click(s.get_by_role(Role::Button, "Type"));
  router.navigate("/a");
  s.act();
  EXPECT_EQ(router.location().path, "/editor");
  EXPECT(s.get_by_text("Leave for /a?"));
  s.click(s.get_by_role(Role::Button, "Stay"));
  EXPECT_EQ(router.location().path, "/editor");
  EXPECT(!s.query_by_text("Leave for /a?"));
  EXPECT(s.get_by_role(Role::Heading, "Editor (unsaved)"));
  // Forward is blocked too; proceeding goes where it was going.
  s.key(Key::Right, platform::ModAlt);
  EXPECT_EQ(router.location().path, "/editor");
  EXPECT(s.get_by_text("Leave for /c?"));
  s.click(s.get_by_role(Role::Button, "Leave"));
  EXPECT_EQ(router.location().path, "/c");
  EXPECT_EQ(router.location().action, HistoryAction::Pop);
  // A predicate decides per navigation.
  router.navigate("/guarded");
  s.act();
  router.navigate("/a");
  s.act();
  EXPECT_EQ(router.location().path, "/a");
  router.back();
  s.act();
  router.navigate("/c");
  s.act();
  EXPECT_EQ(router.location().path, "/guarded");
  s.click(s.get_by_role(Role::Button, "Go anyway"));
  EXPECT_EQ(router.location().path, "/c");
}

TEST(ui_router_blockers_take_part_only_while_their_page_shows) {
  Router router(bk::kTable, {.initial = "/a"});
  Screen s;
  route_errors(s);
  s.mount(App, AppProps{&router});
  // A kept-alive page with unsaved changes blocks leaving it.
  router.navigate("/notes");
  s.act();
  s.click(s.get_by_role(Role::Button, "Type"));
  router.navigate("/a");
  s.act();
  EXPECT_EQ(router.location().path, "/notes");
  s.click(s.get_by_role(Role::Button, "Leave"));
  EXPECT_EQ(router.location().path, "/a");
  // Hidden, it keeps its changes but blocks nothing (its prompt would not show).
  EXPECT(s.get_by_text("Editor (unsaved)"));
  router.navigate("/c");
  s.act();
  EXPECT_EQ(router.location().path, "/c");
  // Shown again, it blocks again.
  router.navigate("/notes");
  s.act();
  EXPECT(s.get_by_role(Role::Heading, "Editor (unsaved)"));
  router.navigate("/a");
  s.act();
  EXPECT(s.get_by_text("Leave for /a?"));
  // A navigation that goes through drops the blocked one.
  s.click(s.get_by_role(Role::Button, "Save"));
  router.navigate("/c");
  s.act();
  EXPECT_EQ(router.location().path, "/c");
  router.navigate("/notes");
  s.act();
  EXPECT(s.get_by_role(Role::Heading, "Editor"));
  EXPECT(!s.query_by_text("Leave for /a?"));
  // The same for a layout's blocker, which stays mounted.
  router.navigate("/locked");
  s.act();
  EXPECT_EQ(router.location().path, "/notes");
  EXPECT(s.get_by_text("Shell blocked /locked"));
  router.navigate("/a");
  s.act();
  EXPECT_EQ(router.location().path, "/a");
  EXPECT(!s.query_by_text("Shell blocked /locked"));
}

// ---------------------------------------------------------------------------------------------
// Loaders

struct UserData {
  String name;  // not trivially destructible: the router destroys it with its match
};
static u32 g_user_loads = 0, g_cancelled = 0, g_slow_n = 0;
static Load g_slow[4];

void load_user(const LoaderArgs& a, Load load) {  // synchronous
  g_user_loads++;
  UserData d;
  d.name.append("User ");
  d.name.append(a.params.get("id"));
  load.resolve(move(d));
}

void load_slow(const LoaderArgs&, Load load) {  // completed later by the test
  g_slow[g_slow_n++ % 4] = load;
  load.on_cancel([] { g_cancelled++; });
}

void load_broken(const LoaderArgs&, Load load) { load.reject("broken loader"); }
void load_gate(const LoaderArgs&, Load load) { load.redirect("/users/7"); }
static bool g_turnstile_open = true;
void load_turnstile(const LoaderArgs&, Load load) {
  if (g_turnstile_open) load.resolve();
  else load.redirect("/users/9");
}

Node* UserPage() { return el(Tag::H1, "", str(use_loader_data<UserData>().name.str())); }
Node* SlowPage() { return el(Tag::H1, "", fmt("Slow %d", use_loader_data<i32>())); }
Node* Skeleton() { return el(Tag::P, "", "Loading..."); }
Node* PageError() {
  RouteError e = use_route_error();
  return el(Tag::H1, "", fmt("Error: %.*s", (int)e.message.len(), e.message.ptr));
}
Node* SectionError() {
  RouteError e = use_route_error();
  return el(Tag::H1, "", fmt("Section error: %.*s", (int)e.message.len(), e.message.ptr));
}
Node* NothingHere() {
  RouteError e = use_route_error();
  return el(Tag::H1, "", fmt("Nothing at %.*s", (int)e.path.len(), e.path.ptr));
}
Node* LoaderShell() {
  Navigation n = use_navigation();
  return div("flex flex-col",
                n.state == NavigationState::Loading ? txt("", fmt("Loading %.*s", (int)n.path.len(), n.path.ptr)) : nullptr,
                Outlet());
}

namespace ld {
inline constexpr Route Root = {.path = "/", .component = LoaderShell};
inline constexpr Route Home = {.parent = &Root, .index = true, .component = HomePage};
inline constexpr Route User = {.parent = &Root, .path = "users/:id", .component = UserPage, .loader = load_user};
inline constexpr Route Slow = {.parent = &Root, .path = "slow/:n", .component = SlowPage, .loader = load_slow};
inline constexpr Route Fallback = {.parent = &Root, .path = "fallback/:n", .component = SlowPage, .loader = load_slow,
                                   .pending = Skeleton};
inline constexpr Route Delayed = {.parent = &Root, .path = "delayed/:n", .component = SlowPage, .loader = load_slow,
                                  .pending = Skeleton, .pending_ms = 300};
inline constexpr Route Broken = {.parent = &Root, .path = "broken", .component = Blank, .loader = load_broken,
                                 .error = PageError};
inline constexpr Route Section = {.parent = &Root, .path = "section", .error = SectionError};
inline constexpr Route Inner = {.parent = &Section, .path = "inner", .component = Blank, .loader = load_broken};
inline constexpr Route Bare = {.parent = &Root, .path = "bare", .component = Blank, .loader = load_broken};
inline constexpr Route Gate = {.parent = &Root, .path = "gate", .component = Blank, .loader = load_gate};
inline constexpr Route Turnstile = {.parent = &Root, .path = "turnstile", .component = Blank, .loader = load_turnstile};
inline constexpr const Route* kTable[] = {&Root,  &Home,    &User,  &Slow, &Fallback, &Delayed,
                                          &Broken, &Section, &Inner, &Bare, &Gate,     &Turnstile};
}  // namespace ld

TEST(ui_router_loaders_run_before_the_page_shows) {
  Router router(ld::kTable, {.not_found = NothingHere});
  Screen s;
  route_errors(s);
  g_user_loads = 0;
  s.mount(App, AppProps{&router});
  // Synchronous: the page shows with its data in the same navigation.
  router.navigate("/users/7");
  EXPECT_EQ(router.location().path, "/users/7");
  s.act();
  EXPECT(s.get_by_role(Role::Heading, "User 7"));
  EXPECT_EQ(g_user_loads, 1);
  router.navigate("/users/7");  // the same location: replaced, the data stays
  s.act();
  EXPECT_EQ(g_user_loads, 1);
  router.revalidate();
  s.act();
  EXPECT_EQ(g_user_loads, 2);
  EXPECT(s.get_by_role(Role::Heading, "User 7"));
  // Pending: the current page stays, the navigation reports Loading.
  g_slow_n = 0;
  router.navigate("/slow/1");
  s.act();
  EXPECT_EQ(router.location().path, "/users/7");
  EXPECT(s.get_by_role(Role::Heading, "User 7"));
  EXPECT(router.navigation().state == NavigationState::Loading);
  EXPECT(s.get_by_text("Loading /slow/1"));
  EXPECT(g_slow[0].active());
  g_slow[0].resolve(5);
  s.act();
  EXPECT_EQ(router.location().path, "/slow/1");
  EXPECT(s.get_by_role(Role::Heading, "Slow 5"));
  EXPECT(!s.query_by_text("Loading /slow/1"));
  EXPECT(!g_slow[0].active());
  // A pending component: the new page shows at once with it, then with the data.
  router.navigate("/fallback/1");
  s.act();
  EXPECT_EQ(router.location().path, "/fallback/1");
  EXPECT(s.get_by_text("Loading..."));
  g_slow[1].resolve(9);
  s.act();
  EXPECT(s.get_by_role(Role::Heading, "Slow 9"));
  // ... after pending_ms.
  router.navigate("/delayed/1");
  s.advance(299);
  EXPECT_EQ(router.location().path, "/fallback/1");
  EXPECT(s.get_by_role(Role::Heading, "Slow 9"));
  s.advance(2);
  EXPECT_EQ(router.location().path, "/delayed/1");
  EXPECT(s.get_by_text("Loading..."));
  g_slow[2].resolve(11);
  s.act();
  EXPECT(s.get_by_role(Role::Heading, "Slow 11"));
}

TEST(ui_router_loaders_are_cancelled_when_navigating_away) {
  Router router(ld::kTable);
  Screen s;
  route_errors(s);
  s.mount(App, AppProps{&router});
  g_slow_n = 0;
  g_cancelled = 0;
  router.navigate("/slow/1");
  Load first = g_slow[0];
  EXPECT(first.active());
  router.navigate("/users/8");  // supersedes it
  s.act();
  EXPECT(!first.active());
  EXPECT_EQ(g_cancelled, 1);
  first.resolve(1);  // stale: ignored
  s.act();
  EXPECT_EQ(router.location().path, "/users/8");
  EXPECT(s.get_by_role(Role::Heading, "User 8"));
  // The same target again keeps its load going.
  router.navigate("/slow/2");
  Load second = g_slow[1];
  router.navigate("/slow/2");
  EXPECT(second.active());
  EXPECT_EQ(g_slow_n, 2);
  second.resolve(2);
  s.act();
  EXPECT(s.get_by_role(Role::Heading, "Slow 2"));
}

TEST(ui_router_loader_errors_show_the_nearest_boundary) {
  Router router(ld::kTable, {.not_found = NothingHere});
  Screen s;
  route_errors(s);
  s.mount(App, AppProps{&router});
  router.navigate("/broken");
  s.act();
  EXPECT(s.get_by_role(Role::Heading, "Error: broken loader"));
  router.navigate("/section/inner");  // no error component: its parent's
  s.act();
  EXPECT(s.get_by_role(Role::Heading, "Section error: broken loader"));
  router.navigate("/bare");  // none in the chain: the router's
  s.act();
  EXPECT(s.get_by_text("Something went wrong"));
  EXPECT(s.get_by_text("broken loader"));
  router.navigate("/no/such/page");
  s.act();
  EXPECT(s.get_by_role(Role::Heading, "Nothing at /no/such/page"));
  // A loader that redirects: the navigation goes there instead (one history entry).
  router.navigate("/");
  u32 n = router.history_length();
  router.navigate("/gate");
  s.act();
  EXPECT_EQ(router.location().path, "/users/7");
  EXPECT_EQ(router.history_length(), n + 1);
  EXPECT(s.get_by_role(Role::Heading, "User 7"));
}

// Going back to an entry whose loader redirects lands on that entry, which becomes the redirect's
// location; the entries ahead stay.
TEST(ui_router_a_redirect_on_back_replaces_its_entry) {
  Router router(ld::kTable);
  Screen s;
  route_errors(s);
  s.mount(App, AppProps{&router});
  g_turnstile_open = true;
  router.navigate("/turnstile");
  router.navigate("/users/1");
  s.act();
  EXPECT_EQ(router.history_length(), 3);
  g_turnstile_open = false;
  router.back();
  s.act();
  EXPECT_EQ(router.location().path, "/users/9");
  EXPECT_EQ(router.location().action, HistoryAction::Pop);
  EXPECT_EQ(router.location().index, 1);
  EXPECT_EQ(router.history_length(), 3);
  EXPECT(router.navigation().state == NavigationState::Idle);
  EXPECT(s.get_by_role(Role::Heading, "User 9"));
  router.forward();
  EXPECT_EQ(router.location().path, "/users/1");
  router.back();
  EXPECT_EQ(router.location().path, "/users/9");
  router.back();
  EXPECT_EQ(router.location().path, "/");
  g_turnstile_open = true;
}

// ---------------------------------------------------------------------------------------------
// Revalidation, pending components and loads that complete late

static Load g_later[8];
static u32 g_later_n = 0, g_later_cancelled = 0;
static i32 g_counted = 0;

void load_later(const LoaderArgs&, Load load) {  // completed by the test
  g_later[g_later_n++ % 8] = load;
  load.on_cancel([] { g_later_cancelled++; });
}
void load_count(const LoaderArgs&, Load load) { load.resolve(++g_counted); }  // synchronous

Node* PageA();
Node* PageB();
Node* PageX() { return el(Tag::H1, "", "Page X"); }

Node* LaterLayout() { return div("flex flex-col", txt("", fmt("Layout %d", use_loader_data<i32>())), Outlet()); }

// A page with state: "<title> <id> = <data>" and a counter.
Node* LaterPage() {
  StateHandle<i32> n = use_state(0);
  const RouteMatch* m = use_route();
  Str title = m ? m->route->title : Str();
  Str id = use_params().get("id");
  i32 data = use_loader_data<i32>();
  return div("flex flex-col",
                el(Tag::H1, "",
                      id.len() ? fmt("%.*s %.*s = %d", (int)title.len(), title.ptr, (int)id.len(), id.ptr, data)
                             : fmt("%.*s = %d", (int)title.len(), title.ptr, data)),
                el(Tag::Button, "", fmt("Count %d", n.get()))->on_click([n] { n.set(n.get() + 1); }));
}

namespace kp {
inline constexpr Route Root = {.path = "/", .component = LoaderShell};
inline constexpr Route Home = {.parent = &Root, .index = true, .component = HomePage};
inline constexpr Route A = {.parent = &Root, .path = "a", .component = LaterPage, .loader = load_count, .title = "A"};
inline constexpr Route Slow = {.parent = &Root, .path = "slow", .component = LaterPage, .loader = load_later, .title = "Slow"};
inline constexpr Route Lay = {.parent = &Root, .path = "lay", .component = LaterLayout, .loader = load_later, .pending = Skeleton};
inline constexpr Route Ed = {.parent = &Lay, .path = "ed", .component = EditorPage};
inline constexpr Route Form = {.parent = &Root, .path = "f", .component = LaterPage, .loader = load_later, .pending = Skeleton,
                               .title = "Form"};
inline constexpr Route Doc = {.parent = &Root, .path = "docs/:id", .component = LaterPage, .loader = load_later,
                              .pending = Skeleton, .title = "Doc"};
inline constexpr Route Kept = {.parent = &Root, .path = "kept/:id", .component = LaterPage, .loader = load_later,
                               .pending = Skeleton, .keep_alive = true, .title = "Kept"};
inline constexpr const Route* kTable[] = {&Root, &Home, &A, &Slow, &Lay, &Ed, &Form, &Doc, &Kept};
}  // namespace kp

// Revalidating while a navigation loads starts it over with fresh loaders (React Router's
// semantics), rather than dropping it.
TEST(ui_router_revalidating_while_a_navigation_loads_starts_it_over) {
  Router router(kp::kTable, {.initial = "/a"});
  Screen s;
  route_errors(s);
  s.mount(App, AppProps{&router});
  g_later_n = g_later_cancelled = 0;
  router.navigate("/slow");
  s.act();
  EXPECT(router.navigation().state == NavigationState::Loading);
  Load first = g_later[0];
  router.revalidate();
  s.act();
  EXPECT_EQ(g_later_cancelled, 1);  // its load went and runs again
  EXPECT_EQ(g_later_n, 2);
  EXPECT(!first.active());
  EXPECT(g_later[1].active());
  EXPECT_EQ(router.location().path, "/a");
  EXPECT(router.navigation().state == NavigationState::Loading);
  EXPECT_EQ(router.navigation().path, "/slow");
  EXPECT(s.get_by_text("Loading /slow"));
  first.resolve(1);  // stale
  s.act();
  EXPECT_EQ(router.location().path, "/a");
  g_later[1].resolve(2);
  s.act();
  EXPECT_EQ(router.location().path, "/slow");
  EXPECT_EQ(router.location().action, HistoryAction::Push);
  EXPECT_EQ(router.history_length(), 2);
  EXPECT(router.navigation().state == NavigationState::Idle);
  EXPECT(s.get_by_role(Role::Heading, "Slow = 2"));
  // Nothing loading: the location that shows loads again in place.
  router.revalidate();
  s.act();
  EXPECT_EQ(g_later_n, 3);
  g_later[2].resolve(3);
  s.act();
  EXPECT(s.get_by_role(Role::Heading, "Slow = 3"));
  EXPECT_EQ(router.history_length(), 2);
}

// A pending component shows only where no page is mounted: revalidations, other params of the route
// that shows and kept-alive pages keep their page (and its state) until the data is there.
TEST(ui_router_pending_components_never_replace_a_mounted_page) {
  Router router(kp::kTable);
  Screen s;
  route_errors(s);
  s.mount(App, AppProps{&router});
  g_later_n = 0;
  router.navigate("/lay/ed");
  s.act();
  EXPECT(s.get_by_text("Loading..."));  // a new page: its pending component
  g_later[0].resolve(1);
  s.act();
  s.click(s.get_by_role(Role::Button, "Type"));
  Element* editor = s.get_by_role(Role::Heading, "Editor (unsaved)");
  router.revalidate();
  s.act();
  EXPECT(!s.query_by_text("Loading..."));
  EXPECT(s.query_by_role(Role::Heading, "Editor (unsaved)") == editor);
  g_later[1].resolve(2);
  s.act();
  EXPECT(s.get_by_text("Layout 2"));
  EXPECT(s.query_by_role(Role::Heading, "Editor (unsaved)") == editor);  // the same page, still dirty
  EXPECT(!s.query_by_text("Leave for /lay/ed?"));
  s.click(s.get_by_role(Role::Button, "Save"));
  // A page that is its route's only level.
  router.navigate("/f");
  s.act();
  g_later[2].resolve(5);
  s.act();
  s.click(s.get_by_role(Role::Button, "Count 0"));
  s.click(s.get_by_role(Role::Button, "Count 1"));
  router.revalidate();
  s.act();
  EXPECT(!s.query_by_text("Loading..."));
  EXPECT(s.get_by_role(Role::Button, "Count 2"));
  g_later[3].resolve(6);
  s.act();
  EXPECT(s.get_by_role(Role::Heading, "Form = 6"));
  EXPECT(s.get_by_role(Role::Button, "Count 2"));
  // Other params of the route that shows: one page instance, the navigation waits for its data.
  router.navigate("/docs/1");
  s.act();
  g_later[4].resolve(10);
  s.act();
  s.click(s.get_by_role(Role::Button, "Count 0"));
  router.navigate("/docs/2");
  s.act();
  EXPECT_EQ(router.location().path, "/docs/1");
  EXPECT(!s.query_by_text("Loading..."));
  EXPECT(router.navigation().state == NavigationState::Loading);
  g_later[5].resolve(20);
  s.act();
  EXPECT(s.get_by_role(Role::Heading, "Doc 2 = 20"));
  EXPECT(s.get_by_role(Role::Button, "Count 1"));
  // A kept-alive page shown again with other params: the same.
  router.navigate("/kept/1");
  s.act();
  g_later[6].resolve(30);
  s.act();
  s.click(s.get_by_role(Role::Button, "Count 0"));
  router.navigate("/a");
  s.act();
  router.navigate("/kept/2");
  s.act();
  EXPECT_EQ(router.location().path, "/a");
  g_later[7].resolve(40);
  s.act();
  EXPECT(s.get_by_role(Role::Heading, "Kept 2 = 40"));
  EXPECT(s.get_by_role(Role::Button, "Count 1"));
}

// A shell whose blocker holds navigations while it is dirty.
Node* RedirectShell() {
  StateHandle<bool> dirty = use_state(false);
  Blocker b = use_blocker(dirty.get());
  Str next = b.next_path();
  return div("flex h-screen flex-col",
                el(Tag::Button, "", dirty.get() ? Str("Dirty") : Str("Clean"))->on_click([dirty] { dirty.set(!dirty.get()); }),
                b.state == BlockerState::Blocked
                    ? div("", txt("", fmt("Blocked %.*s", (int)next.len(), next.ptr)),
                             el(Tag::Button, "", "Stay")->on_click([b] { b.reset(); }),
                             el(Tag::Button, "", "Proceed")->on_click([b] { b.proceed(); }))
                    : nullptr,
                div("min-h-0 flex-1", Outlet()));
}

Node* TransitionRedirectShell() {
  return div("grid h-screen",
                Outlet({.classes = "col-start-1 row-start-1 data-[state=closed]:animate-out data-[state=closed]:fade-out-0 "
                                       "duration-200",
                            .transitions = true}));
}

namespace rd {
inline constexpr Route Root = {.path = "/", .component = RedirectShell};
inline constexpr Route A = {.parent = &Root, .path = "a", .component = PageA};
inline constexpr Route B = {.parent = &Root, .path = "b", .component = PageB};
inline constexpr Route X = {.parent = &Root, .path = "x", .component = PageX};
inline constexpr Route K = {.parent = &Root, .path = "k", .component = LaterPage, .loader = load_later, .pending = Skeleton,
                            .keep_alive = true, .title = "Kept"};
inline constexpr Route F = {.parent = &Root, .path = "f", .component = LaterPage, .loader = load_later, .pending = Skeleton,
                            .title = "Form"};
inline constexpr Route S = {.parent = &Root, .path = "s", .component = LaterPage, .loader = load_later, .title = "Slow"};
inline constexpr const Route* kTable[] = {&Root, &A, &B, &X, &K, &F, &S};
inline constexpr Route TRoot = {.path = "/", .component = TransitionRedirectShell};
inline constexpr Route TA = {.parent = &TRoot, .path = "a", .component = PageA};
inline constexpr Route TB = {.parent = &TRoot, .path = "b", .component = PageB};
inline constexpr Route TX = {.parent = &TRoot, .path = "x", .component = PageX};
inline constexpr Route TF = {.parent = &TRoot, .path = "f", .component = LaterPage, .loader = load_later, .pending = Skeleton,
                             .title = "Form"};
inline constexpr const Route* kTransitions[] = {&TRoot, &TA, &TB, &TX, &TF};
}  // namespace rd

// A loader redirects the navigation that loads it, or the location that shows while nothing loads
// (its blockers decide); redirects of loads nobody waits for anymore are ignored.
TEST(ui_router_late_redirects_move_only_what_they_load) {
  {
    Router router(rd::kTable, {.initial = "/a"});
    Screen s;
    route_errors(s);
    s.mount(App, AppProps{&router});
    g_later_n = 0;
    // A kept-alive page left while it loads.
    router.navigate("/k");
    s.act();
    EXPECT(s.get_by_text("Loading..."));
    router.navigate("/b");
    s.act();
    g_later[0].redirect("/a");
    s.act();
    EXPECT_EQ(router.location().path, "/b");
    // The location a loading navigation leaves.
    router.navigate("/f");
    s.act();
    router.navigate("/s");
    s.act();
    EXPECT(router.navigation().state == NavigationState::Loading);
    g_later[1].redirect("/x");
    s.act();
    EXPECT_EQ(router.location().path, "/f");
    EXPECT(router.navigation().state == NavigationState::Loading);
    EXPECT(g_later[2].active());  // the navigation's load goes on
    g_later[2].resolve(7);
    s.act();
    EXPECT_EQ(router.location().path, "/s");
    // The location that shows, nothing loading: it is replaced, if its blockers let it.
    router.navigate("/f");
    s.act();
    u32 n = router.history_length();
    s.click(s.get_by_role(Role::Button, "Clean"));
    g_later[3].redirect("/x");
    s.act();
    EXPECT_EQ(router.location().path, "/f");
    EXPECT(s.get_by_text("Blocked /x"));
    s.click(s.get_by_role(Role::Button, "Proceed"));
    EXPECT_EQ(router.location().path, "/x");
    EXPECT_EQ(router.history_length(), n);
    // A revalidation's redirect asks them too (a revalidation does not); stopped, the revalidation
    // is over and the page stays.
    s.click(s.get_by_role(Role::Button, "Dirty"));
    router.navigate("/f");
    s.act();
    g_later[4].resolve(8);
    s.act();
    s.click(s.get_by_role(Role::Button, "Clean"));
    router.revalidate();
    s.act();
    g_later[5].redirect("/a");
    s.act();
    EXPECT(s.get_by_text("Blocked /a"));
    EXPECT(router.navigation().state == NavigationState::Idle);
    s.click(s.get_by_role(Role::Button, "Stay"));
    EXPECT_EQ(router.location().path, "/f");
    EXPECT(s.get_by_role(Role::Heading, "Form = 8"));
  }
  {
    // A page leaving with its exit animation.
    Router router(rd::kTransitions, {.initial = "/a"});
    Screen s({.animate = true});
    route_errors(s);
    s.mount(App, AppProps{&router});
    g_later_n = 0;
    router.navigate("/f");
    s.act();
    router.navigate("/b");
    s.act();
    EXPECT(s.get_by_text("Loading..."));  // leaving
    g_later[0].redirect("/x");
    s.act();
    EXPECT_EQ(router.location().path, "/b");
    s.advance(250);
    EXPECT_EQ(router.location().path, "/b");
    EXPECT(!s.query_by_text("Loading..."));
  }
}

// ---------------------------------------------------------------------------------------------
// Relative navigation

static Navigator g_nav;

Node* NavPage() {
  g_nav = use_navigate();
  return div("", txt("", "Task"), Link({.to = "../settings"}, "Project settings"));
}

namespace rl {
inline constexpr Route Root = {.path = "/", .component = nullptr};  // no component: an Outlet
struct ProjectParams {
  Str project;
};
inline constexpr auto Project = route<ProjectParams>({.parent = &Root, .path = "projects/:project"});
struct TaskParams {
  Str project;
  Str task;
};
inline constexpr auto Task = route<TaskParams>({.parent = &Project, .path = ":task", .component = NavPage});
inline constexpr Route Settings = {.parent = &Project, .path = "settings", .component = NavPage};
inline constexpr Route Deep = {.parent = &Root, .path = "a/b/:c", .component = NavPage};
inline constexpr const Route* kTable[] = {&Root, &Project, &Task, &Settings, &Deep};
}  // namespace rl

TEST(ui_router_relative_navigation) {
  Router router(rl::kTable, {.initial = "/projects/p1/42"});
  Screen s;
  route_errors(s);
  s.mount(App, AppProps{&router});
  EXPECT_EQ(find_attr(link(s, "Project settings"), "href")->value, "/projects/p1/settings");
  struct Case {
    Str to;
    Relative rel;
    Str want;
  } cases[] = {
      {"..", Relative::Route, "/projects/p1"},
      {"../settings", Relative::Route, "/projects/p1/settings"},
      {"edit", Relative::Route, "/projects/p1/42/edit"},
      {".", Relative::Route, "/projects/p1/42"},
      {"../..", Relative::Route, "/"},
      {"/abs/./x/../y", Relative::Route, "/abs/y"},
      {"..", Relative::Path, "/projects/p1"},
      {"../../p2", Relative::Path, "/projects/p2"},
  };
  for (const Case& c : cases) {
    router.navigate("/projects/p1/42");
    s.act();
    g_nav(c.to, {.relative = c.rel});
    EXPECTF(router.location().path == c.want, "%.*s: got %.*s", (int)c.to.len(), c.to.ptr, (int)router.location().path.len(),
            router.location().path.ptr);
  }
  // ".." goes up a route, however many segments it has.
  router.navigate("/a/b/7");
  s.act();
  g_nav("..");
  EXPECT_EQ(router.location().path, "/");
  router.navigate("/a/b/7");
  s.act();
  g_nav("..", {.relative = Relative::Path});
  EXPECT_EQ(router.location().path, "/a/b");
  // Typed routes.
  g_nav(rl::Task, {.project = "p2", .task = "7"});
  EXPECT_EQ(router.location().path, "/projects/p2/7");
  s.act();
  g_nav.back();
  EXPECT_EQ(router.location().path, "/a/b");
}

static Navigator g_mount_nav;

Node* ProjectShellPage() {
  Navigator nav = use_navigate();
  use_effect([nav] { g_mount_nav = nav; });  // on mount only: keeps its first Navigator
  Str pid = use_params().get("pid");
  return div("", el(Tag::H1, "", fmt("Project %.*s", (int)pid.len(), pid.ptr)), Outlet());
}
Node* ProjectSettingsPage() { return el(Tag::H2, "", "Project settings"); }
Node* TopSettingsPage() { return el(Tag::H2, "", "Top settings"); }

namespace nv {
inline constexpr Route Root = {.path = "/"};
inline constexpr Route Project = {.parent = &Root, .path = "projects/:pid", .component = ProjectShellPage};
inline constexpr Route ProjectSettings = {.parent = &Project, .path = "settings", .component = ProjectSettingsPage};
inline constexpr Route Settings = {.parent = &Root, .path = "settings", .component = TopSettingsPage};
inline constexpr const Route* kTable[] = {&Root, &Project, &ProjectSettings, &Settings};
}  // namespace nv

// A Navigator captured before its page rendered with other params (its match went) resolves from its
// route's current match, not from the root.
TEST(ui_router_a_navigator_that_outlived_its_match_resolves_from_its_route) {
  Router router(nv::kTable, {.initial = "/projects/1"});
  Screen s;
  route_errors(s);
  s.mount(App, AppProps{&router});
  router.navigate("/projects/2");
  s.act();
  EXPECT(s.get_by_role(Role::Heading, "Project 2"));
  g_mount_nav("settings");
  EXPECT_EQ(router.location().path, "/projects/2/settings");
  s.act();
  EXPECT(s.get_by_role(Role::Heading, "Project settings"));
  // Once its page left, relative paths have nothing to start from (ignored); absolute ones go.
  router.navigate("/settings");
  s.act();
  EXPECT(s.get_by_role(Role::Heading, "Top settings"));
  g_mount_nav("settings");
  EXPECT_EQ(router.location().path, "/settings");
  g_mount_nav("/projects/3");
  EXPECT_EQ(router.location().path, "/projects/3");
}

static StateHandle<i32> g_deps_tick;
static i32 g_deps_renders = 0, g_nav_effects = 0, g_blocker_effects = 0;

Node* DepsPage() {
  g_deps_renders++;
  g_deps_tick = use_state(0);
  Navigator nav = use_navigate();
  Blocker b = use_blocker(false);
  use_effect([] { g_nav_effects++; }, nav);
  use_effect([] { g_blocker_effects++; }, b);
  return el(Tag::P, "", fmt("Tick %d", g_deps_tick.get()));
}

namespace dp {
inline constexpr Route Root = {.path = "/", .component = DepsPage};
inline constexpr const Route* kTable[] = {&Root};
}  // namespace dp

// Navigators and Blockers compare by value: an effect that depends on one runs again only when it
// changes, not on every render of its component.
TEST(ui_router_navigator_and_blocker_dependencies_compare_by_value) {
  g_deps_renders = g_nav_effects = g_blocker_effects = 0;
  Router router(dp::kTable, {.initial = "/"});
  Screen s;
  route_errors(s);
  s.mount(App, AppProps{&router});
  for (i32 i = 1; i < 10; i++) {
    g_deps_tick.set(i);
    s.act();
  }
  EXPECT(s.query_by_text("Tick 9"));
  EXPECT_EQ(g_deps_renders, 10);
  EXPECT_EQ(g_nav_effects, 1);
  EXPECT_EQ(g_blocker_effects, 1);
}

// ---------------------------------------------------------------------------------------------
// Transitions, breadcrumbs

Node* PageA() { return el(Tag::H1, "", "Page A"); }
Node* PageB() { return el(Tag::H1, "", "Page B"); }
Node* TransitionShell() {
  return div("grid h-screen",
                Outlet({.classes = "col-start-1 row-start-1 data-[state=closed]:animate-out data-[state=closed]:fade-out-0 "
                                       "duration-200",
                            .transitions = true}));
}
Node* PlainTransitionShell() { return div("grid h-screen", Outlet({.transitions = true})); }

namespace tr {
inline constexpr Route Root = {.path = "/", .component = TransitionShell};
inline constexpr Route A = {.parent = &Root, .path = "a", .component = PageA};
inline constexpr Route B = {.parent = &Root, .path = "b", .component = PageB};
inline constexpr Route K = {.parent = &Root, .path = "k", .component = SettingsPage, .keep_alive = true};
inline constexpr const Route* kTable[] = {&Root, &A, &B, &K};
inline constexpr Route PlainRoot = {.path = "/", .component = PlainTransitionShell};
inline constexpr Route PlainA = {.parent = &PlainRoot, .path = "a", .component = PageA};
inline constexpr Route PlainB = {.parent = &PlainRoot, .path = "b", .component = PageB};
inline constexpr const Route* kPlain[] = {&PlainRoot, &PlainA, &PlainB};
}  // namespace tr

Str state_of(Element* page) {
  const Attr* a = page && page->parent ? find_attr(page->parent, "data-state") : nullptr;
  return a ? a->value : Str("?");
}

TEST(ui_router_transitions_keep_the_page_being_left) {
  Router router(tr::kTable, {.initial = "/a"});
  Screen s({.animate = true});  // the exit animations run on the fake clock
  route_errors(s);
  s.mount(App, AppProps{&router});
  Element* a = s.get_by_role(Role::Heading, "Page A");
  EXPECT_EQ(state_of(a), "open");
  router.navigate("/b");
  s.act();
  // Both show: A closing (its exit animation runs, 200 ms; inert), B opening.
  EXPECT(s.query_by_text("Page A") == a);
  EXPECT_EQ(state_of(a), "closed");
  EXPECT(a->parent->style->animation.name == AnimationName::Exit);
  EXPECT_EQ(a->parent->style->animation.duration_ms, 200);
  Element* b = s.get_by_role(Role::Heading, "Page B");
  EXPECT_EQ(state_of(b), "open");
  s.advance(150);
  EXPECT(s.query_by_text("Page A"));
  s.advance(60);
  EXPECT(!s.query_by_text("Page A"));
  // Back while B is leaving: B opens again (the same element), A leaves.
  router.navigate("/a");
  s.act();
  s.advance(100);
  router.navigate("/b");
  s.act();
  EXPECT(s.get_by_role(Role::Heading, "Page B") == b);
  EXPECT_EQ(state_of(b), "open");
  s.advance(250);
  EXPECT(!s.query_by_text("Page A"));
  EXPECT(s.get_by_role(Role::Heading, "Page B") == b);
  // A kept-alive page leaves with its animation, then hides.
  router.navigate("/k");
  s.act();
  s.click(s.get_by_role(Role::Button, "Settings 0"));
  router.navigate("/a");
  s.act();
  Element* k = s.get_by_text("Settings 1");
  REQUIRE(k);
  EXPECT_EQ(state_of(k), "closed");
  EXPECT(find_attr(k->parent, "hidden") == nullptr);
  s.advance(210);
  EXPECT(s.get_by_text("Settings 1") == k);
  EXPECT(find_attr(k->parent, "hidden") != nullptr);
  router.navigate("/k");
  s.act();
  EXPECT(s.get_by_role(Role::Button, "Settings 1") == k);
  EXPECT_EQ(state_of(k), "open");
}

// Pages with a button in the same place: the leaving one paints above the entering one.
Node* PressPageA() {
  Navigator nav = use_navigate();
  return div("flex flex-col gap-2", el(Tag::H1, "h-10", "Page A"),
                el(Tag::Button, "h-10 w-40", "Go to B")->on_click([nav] { nav("/b"); }));
}
Node* PressPageB() {
  StateHandle<i32> n = use_state(0);
  return div("flex flex-col gap-2", el(Tag::H1, "h-10", "Page B"),
                el(Tag::Button, "h-10 w-40", fmt("Pressed %d", n.get()))->on_click([n] { n.set(n.get() + 1); }));
}

namespace tp {
inline constexpr Route Root = {.path = "/", .component = TransitionShell};
inline constexpr Route A = {.parent = &Root, .path = "a", .component = PressPageA};
inline constexpr Route B = {.parent = &Root, .path = "b", .component = PressPageB};
inline constexpr const Route* kTable[] = {&Root, &A, &B};
}  // namespace tp

// The page leaving paints above the entering one while it fades (opacity makes it a stacking
// context), yet the pointer and the focus reach the entering page: it is inert.
TEST(ui_router_a_leaving_page_is_inert) {
  Router router(tp::kTable, {.initial = "/a"});
  Screen s({.animate = true});
  route_errors(s);
  s.mount(App, AppProps{&router});
  Element* go = s.get_by_role(Role::Button, "Go to B");
  s.focus(go);
  s.key(Key::Enter);  // the focused button navigates: the focus is in the page that leaves
  EXPECT_EQ(router.location().path, "/b");
  s.advance(50);  // fading (opacity < 1)
  Element* a = s.get_by_text("Page A");
  REQUIRE(a);
  Element* slot = a;  // the route's wrapper
  while (slot && !find_attr(slot, "data-slot")) slot = slot->parent;
  REQUIRE(slot);
  EXPECT_EQ(find_attr(slot, "data-state")->value, "closed");
  EXPECT(find_attr(slot, "inert") != nullptr);
  EXPECT(slot->style->animation.name == AnimationName::Exit);
  EXPECT(!is_focusable(go));
  EXPECT(s.doc.focus != go);  // it lost the focus
  // A press where both buttons are reaches the entering page's.
  Element* pressed = s.get_by_role(Role::Button, "Pressed 0");
  s.click(pressed);
  EXPECT(s.get_by_role(Role::Button, "Pressed 1"));
  EXPECT(s.query_by_text("Page A"));  // still leaving
  // Tab skips it.
  s.tab();
  EXPECT(s.doc.focus == pressed);
  s.advance(200);
  EXPECT(!s.query_by_text("Page A"));
}

TEST(ui_router_transitions_without_an_exit_animation_end_at_once) {
  Router router(tr::kPlain, {.initial = "/a"});
  Screen s({.animate = true});
  route_errors(s);
  s.mount(App, AppProps{&router});
  router.navigate("/b");
  s.act();
  EXPECT(!s.query_by_role(Role::Heading, "Page A"));
  EXPECT(s.get_by_role(Role::Heading, "Page B"));
}

static Navigator g_outside;

Node* Crumbs() {
  g_outside = use_navigate();  // outside the routes
  String line;
  for (const RouteMatch* m : use_matches()) {
    if (!m->route->title.len()) continue;
    if (line.len()) line.append(" / ");
    line.append(m->route->title);
  }
  return el(Tag::Nav, "", str(line.str()))->aria("label", "Breadcrumbs");
}

Node* CrumbApp(const AppProps& p) {
  return RouterProvider(p.router, component(Crumbs), Link({.to = "settings"}, "Outside settings"), Outlet());
}

TEST(ui_router_matches_make_breadcrumbs) {
  Router router(pg::kTable, {.initial = "/docs/4"});
  Screen s;
  route_errors(s);
  s.mount(CrumbApp, AppProps{&router});
  Element* nav = s.get_by_role(Role::Navigation, "Breadcrumbs");
  EXPECT_EQ(testing::text_content(nav).str(), "Home / Docs / Doc");
  router.navigate("/about");
  s.act();
  EXPECT_EQ(testing::text_content(nav).str(), "Home");
}

// Outside the routes (an app shell around the Outlet), relative paths resolve from the root;
// Router::navigate resolves them from the current location's deepest route.
TEST(ui_router_outside_the_routes_paths_resolve_from_the_root) {
  Router router(pg::kTable, {.initial = "/docs/4"});
  Screen s;
  route_errors(s);
  s.mount(CrumbApp, AppProps{&router});
  EXPECT_EQ(find_attr(link(s, "Outside settings"), "href")->value, "/settings");
  g_outside("about");
  EXPECT_EQ(router.location().path, "/about");
  s.act();
  EXPECT_EQ(find_attr(link(s, "Outside settings"), "href")->value, "/settings");
  router.navigate("/docs/4");
  router.navigate("..");  // from the doc route: up one route
  EXPECT_EQ(router.location().path, "/docs");
  router.navigate("5");  // below the deepest route (the docs index: its parent's path)
  EXPECT_EQ(router.location().path, "/docs/5");
  router.navigate("/no/such/page");
  router.navigate("..", {.relative = Relative::Path});  // no route matched: from the path
  EXPECT_EQ(router.location().path, "/no/such");
}

// The router's components render purely: rendering again changes nothing (Ui::verify).
TEST(ui_router_renders_are_pure) {
  Router router(pg::kTable);
  Screen s;
  route_errors(s);
  s.mount(App, AppProps{&router});
  const char* paths[] = {"/docs/1", "/settings", "/docs/2", "/about", "/docs", "/"};
  for (const char* p : paths) {
    router.navigate(cstr(p));
    s.act();
    String report;
    EXPECTF(s.ui.verify(&report), "%s: %s", p, report.c_str());
  }
  router.back();
  s.act();
  String report;
  EXPECTF(s.ui.verify(&report), "back: %s", report.c_str());
}

// ---------------------------------------------------------------------------------------------
// Benchmarks (numbers print with -v)

static void bench(const char* fmt, ...) IW_PRINTF(1, 2);
static void bench(const char* fmt, ...) {
  if (!test::verbose()) return;
  va_list args;
  va_start(args, fmt);
  printf("  [bench] ");
  vprintf(fmt, args);
  printf("\n");
  va_end(args);
}

TEST(ui_router_bench_match_500_routes) {
  // The root, then 20 sections of 22 static pages, a :param page and a splat: 501 routes.
  constexpr u32 kSections = 20, kPages = 22;
  Array<String> names;
  names.reserve(kSections * (kPages + 1));
  Array<Route> routes;
  routes.reserve(1 + kSections * (kPages + 3));  // addresses stay: children point at parents
  routes.push(Route{.path = "/", .component = Blank});
  for (u32 i = 0; i < kSections; i++) {
    String& sec = names.emplace();
    sec.appendf("s%u", i);
    Route& section = routes.push(Route{.parent = &routes[0], .component = Blank});
    section.path = sec.str();
    const Route* sp = &section;
    for (u32 j = 0; j < kPages; j++) {
      String& page = names.emplace();
      page.appendf("p%u", j);
      Route& r = routes.push(Route{.parent = sp, .component = Blank});
      r.path = page.str();
    }
    routes.push(Route{.parent = sp, .path = ":id", .component = Blank});
    routes.push(Route{.parent = sp, .path = "*", .component = Blank});
  }
  Array<const Route*> table;
  for (const Route& r : routes) table.push(&r);
  u64 t0 = time_ns();
  Router router(table.slice());
  f64 compile_ms = ms_since(t0);
  // Paths: mostly static pages, then params, splats and misses.
  Array<String> paths;
  Rng rng;
  for (u32 i = 0; i < 1024; i++) {
    String& p = paths.emplace();
    u32 kind = rng.below(10), s = rng.below(kSections);
    if (kind < 6) p.appendf("/s%u/p%u", s, rng.below(kPages));
    else if (kind < 8) p.appendf("/s%u/item-%u", s, rng.below(1000));
    else if (kind < 9) p.appendf("/s%u/files/%u/deeper/still", s, rng.below(100));
    else p.appendf("/nowhere/%u", rng.below(100));
  }
  u32 found = 0;
  Params params;
  for (const String& p : paths) found += router.match(p.str(), &params) != nullptr;
  EXPECT(found > 900 && found < 1024);
  EXPECT(router.match("/s3/p7") == &routes[1 + 3 * (kPages + 3) + 1 + 7]);
  EXPECT(router.match("/s3/x9", &params) == &routes[1 + 3 * (kPages + 3) + 1 + kPages]);
  EXPECT_EQ(params.get("id"), "x9");
  u64 a0 = heap_alloc_count();
  f64 best = 1e30;
  for (u32 round = 0; round < 8; round++) {
    u64 t = time_ns();
    for (const String& p : paths) found += router.match(p.str(), &params) != nullptr;
    best = min(best, (f64)(time_ns() - t) / paths.len);
  }
  u64 allocs = heap_alloc_count() - a0;
  EXPECT_EQ(allocs, 0);
  bench("match with %u routes: %.0f ns per path (best of 8 rounds of %u paths: static, :param, splat, misses), "
        "compiled in %.3f ms, %llu heap allocations",
        routes.len, best, paths.len, compile_ms, (unsigned long long)allocs);
  // A navigation: resolve, match, build the chain, commit (no UI). The first pass over the paths fills
  // the pools (match records, snapshots, history entries).
  for (const String& p : paths) router.navigate(p.str());
  a0 = heap_alloc_count();
  t0 = time_ns();
  constexpr u32 kNavs = 2000;
  for (u32 i = 0; i < kNavs; i++) router.navigate(paths[i % paths.len].str());
  f64 nav_ns = (f64)(time_ns() - t0) / kNavs;
  allocs = heap_alloc_count() - a0;
  EXPECT_EQ(allocs, 0);
  bench("navigate (resolve, match, chain, history, commit; no UI): %.0f ns, %llu heap allocations in %u navigations", nav_ns,
        (unsigned long long)allocs, kNavs);
}

// A 10k element app: a sidebar of 1667 rows (6 elements each) in the shared layout, small pages in
// its Outlet.
struct BenchRowProps {
  u32 id = 0;
};

Node* BenchRow(const BenchRowProps& p) {
  return div("flex h-9 items-center gap-2 border-b px-4", txt("text-sm font-medium", fmt("Row %u", p.id)),
                txt("text-xs text-muted-foreground", fmt("%u", p.id * 7)), icon("size-4", 1),
                el(Tag::Button, "ml-auto h-8 rounded-md px-3", "Edit"));
}

Node* BenchShell() {
  return div("flex h-screen",
                el(Tag::Aside, "w-72 shrink-0 overflow-auto",
                      repeat(1667, [&](u32 i) { return component(BenchRow, BenchRowProps{i})->key(i); })),
                el(Tag::Main, "flex-1 overflow-auto p-6", Outlet())->ref(use_scroll_restoration()));
}

Node* BenchPage() {
  const RouteMatch* m = use_route();
  Str name = m ? m->route->title : Str();
  return div("flex flex-col gap-2", el(Tag::H1, "text-xl font-semibold", name),
                repeat(6, [&](u32 i) {
                  return div("flex gap-2", txt("text-sm", fmt("%.*s line %u", (int)name.len(), name.ptr, i)),
                                el(Tag::Button, "h-8 px-3", "Action"))
                      ->key(i);
                }));
}

// A page of a route with a param (the docs app's pages): the instance stays, it renders again.
Node* BenchDocPage() {
  Str id = use_params().get("id");
  return div("flex flex-col gap-2", el(Tag::H1, "text-xl font-semibold", fmt("Document %.*s", (int)id.len(), id.ptr)),
                repeat(6, [&](u32 i) {
                  return div("flex gap-2", txt("text-sm", fmt("Document %.*s, line %u", (int)id.len(), id.ptr, i)),
                                el(Tag::Button, "h-8 px-3", "Action"))
                      ->key(i);
                }));
}

namespace bn {
inline constexpr Route Root = {.path = "/", .component = BenchShell};
inline constexpr Route A = {.parent = &Root, .path = "a", .component = BenchPage, .title = "Alpha"};
inline constexpr Route B = {.parent = &Root, .path = "b", .component = BenchPage, .title = "Beta"};
inline constexpr Route KA = {.parent = &Root, .path = "ka", .component = BenchPage, .keep_alive = true, .title = "Kept alpha"};
inline constexpr Route KB = {.parent = &Root, .path = "kb", .component = BenchPage, .keep_alive = true, .title = "Kept beta"};
inline constexpr Route Doc = {.parent = &Root, .path = "doc/:id", .component = BenchDocPage, .title = "Document"};
inline constexpr const Route* kTable[] = {&Root, &A, &B, &KA, &KB, &Doc};
}  // namespace bn

struct NavBench {
  f64 navigate_us = 1e30;  // best
  f64 frame_us = 1e30;
  u64 navigate_allocs = 0;
  u64 frame_allocs = 0;
  FrameStats stats;
};

NavBench measure_navigations(Screen& s, Router& router, Str a, Str b, u32 rounds) {
  NavBench r;
  for (u32 i = 0; i < 8; i++) {  // warm up the pools
    router.navigate(i % 2 ? a : b);
    s.act();
  }
  for (u32 i = 0; i < rounds; i++) {
    u64 c0 = heap_alloc_count();
    u64 t0 = time_ns();
    router.navigate(i % 2 ? a : b);
    u64 t1 = time_ns();
    u64 c1 = heap_alloc_count();
    s.rt.frame(nullptr);
    u64 t2 = time_ns();
    r.navigate_allocs += c1 - c0;
    r.frame_allocs += heap_alloc_count() - c1;
    r.navigate_us = min(r.navigate_us, (f64)(t1 - t0) * 1e-3);
    r.frame_us = min(r.frame_us, (f64)(t2 - t1) * 1e-3);
    r.stats = s.rt.stats;
    s.act();
  }
  return r;
}

TEST(ui_router_bench_navigation_in_a_10k_element_app) {
  Router router(bn::kTable, {.initial = "/a"});
  Screen s;
  route_errors(s);
  s.mount(App, AppProps{&router});
  MemoryStats m = s.ui.memory();
  EXPECT(m.elements > 10000);
  u32 rounds = test::verbose() ? 200 : 20;
  NavBench plain = measure_navigations(s, router, "/a", "/b", rounds);
  EXPECT_EQ(plain.navigate_allocs, 0);
  // The shared layout and its 1667 rows are not rendered again: the provider, two outlets and the page.
  EXPECT(plain.stats.render.rendered <= 6);
  bench("navigate between pages under a shared layout (%u elements): navigate %.1f us, frame %.1f us (%u components "
        "rendered, %u elements created, %u removed, restyled %u, laid out %u); heap allocations: %llu navigating, %llu in "
        "%u frames (page mounts: text layouts)",
        m.elements, plain.navigate_us, plain.frame_us, plain.stats.render.rendered, plain.stats.render.created,
        plain.stats.render.removed, plain.stats.style.changed, (u32)plain.stats.layout.runs,
        (unsigned long long)plain.navigate_allocs, (unsigned long long)plain.frame_allocs, rounds);
  NavBench kept = measure_navigations(s, router, "/ka", "/kb", rounds);
  EXPECT_EQ(kept.navigate_allocs, 0);
  EXPECT_EQ(kept.stats.render.created, 0);  // kept alive: shown and hidden, never mounted again
  bench("navigate between kept-alive pages: navigate %.1f us, frame %.1f us (%u components rendered, %u elements "
        "created, restyled %u, laid out %u); heap allocations: %llu navigating, %llu in %u frames",
        kept.navigate_us, kept.frame_us, kept.stats.render.rendered, kept.stats.render.created, kept.stats.style.changed,
        (u32)kept.stats.layout.runs, (unsigned long long)kept.navigate_allocs, (unsigned long long)kept.frame_allocs, rounds);
  NavBench params = measure_navigations(s, router, "/doc/1", "/doc/2", rounds);
  EXPECT_EQ(params.navigate_allocs, 0);
  EXPECT_EQ(params.stats.render.created, 0);  // one page instance: its elements change
  EXPECT(params.stats.render.rendered <= 6);
  bench("navigate between params of one route: navigate %.1f us, frame %.1f us (%u components rendered, %u elements "
        "changed, restyled %u, laid out %u); heap allocations: %llu navigating, %llu in %u frames",
        params.navigate_us, params.frame_us, params.stats.render.rendered, params.stats.render.changed,
        params.stats.style.changed, (u32)params.stats.layout.runs, (unsigned long long)params.navigate_allocs,
        (unsigned long long)params.frame_allocs, rounds);
}

}  // namespace iw::ui::test_router
