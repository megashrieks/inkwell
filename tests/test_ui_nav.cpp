// Navigation components (src/ui/components): Breadcrumb and Pagination, with their router
// integration and their gallery pages.
#include "test.h"
#include "ui/components/components.h"
#include "ui/router.h"
#include "ui/testing.h"
#include "../apps/gallery/gallery_app.h"

namespace iw::ui::test_nav {

using namespace components;
using platform::Key;
using testing::Match;
using testing::Role;
using testing::Screen;

static void nav_errors(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

struct NavAppProps {
  Router* router = nullptr;
  bool operator==(const NavAppProps&) const = default;
};
Node* NavApp(const NavAppProps& p) { return RouterProvider(p.router); }

Str attr_of(const Element* el, Str name) {
  const Attr* a = el ? find_attr(el, name) : nullptr;
  return a ? a->value : Str("?");
}

// ---------------------------------------------------------------------------------------------
// Breadcrumb

Node* CrumbPage() {
  const RouteMatch* m = use_route();
  return el(Tag::H1, "", m ? m->route->title : Str());
}
// The trail above the page.
Node* CrumbShell() { return div("flex flex-col gap-4", RouteBreadcrumb(), Outlet()); }

namespace bc {
inline constexpr Route Root = {.path = "/", .component = CrumbShell, .title = "Home"};
inline constexpr Route Docs = {.parent = &Root, .path = "docs", .title = "Docs"};  // no component: an Outlet
inline constexpr Route Group = {.parent = &Docs};                                  // a pathless layout, no title
inline constexpr Route Doc = {.parent = &Group, .path = ":id", .component = CrumbPage, .title = "Document"};
inline constexpr Route Settings = {.parent = &Root, .path = "settings", .component = CrumbPage, .title = "Settings"};
inline constexpr const Route* kTable[] = {&Root, &Docs, &Group, &Doc, &Settings};
}  // namespace bc

// the registry's structure, roles and classes: a nav landmark around a list, links, the current page,
// separators hidden from assistive technology.
Node* StaticCrumbs() {
  return Breadcrumb({},
                    BreadcrumbList({}, BreadcrumbItem({}, BreadcrumbLink({.to = "/docs/1"}, "Docs")),
                                   BreadcrumbSeparator(), BreadcrumbItem({}, BreadcrumbEllipsis()),
                                   BreadcrumbSeparator({}, icon("", icons::Slash)),
                                   BreadcrumbItem({}, BreadcrumbPage({}, "Breadcrumb"))));
}
namespace bs {
inline constexpr Route Root = {.path = "/", .component = StaticCrumbs};
inline constexpr Route Doc = {.parent = &Root, .path = "docs/:id", .component = CrumbPage, .title = "Document"};
inline constexpr const Route* kTable[] = {&Root, &Doc};
}  // namespace bs

TEST(ui_nav_breadcrumb_structure_and_accessibility) {
  Router router(bs::kTable);
  Screen s;
  nav_errors(s);
  s.mount(NavApp, NavAppProps{&router});
  Element* nav = s.get_by_role(Role::Navigation, "breadcrumb");
  REQUIRE(nav);
  EXPECT_EQ(attr_of(nav, "data-slot"), "breadcrumb");
  Element* list = s.within(nav).get_by_role(Role::List);
  REQUIRE(list);
  EXPECT_EQ(attr_of(list, "data-slot"), "breadcrumb-list");
  EXPECT_EQ(s.within(list).get_all_by_role(Role::ListItem).len, 3);  // the separators are presentation
  Element* link = s.get_by_role(Role::Link, "Docs");
  REQUIRE(link);
  EXPECT(link->tag == Tag::A);
  EXPECT_EQ(attr_of(link, "data-slot"), "breadcrumb-link");
  EXPECT_EQ(attr_of(link, "href"), "/docs/1");
  EXPECT(is_tabbable(link));
  Element* page = s.get_by_role(Role::Link, "Breadcrumb");
  REQUIRE(page);
  EXPECT_EQ(attr_of(page, "data-slot"), "breadcrumb-page");
  EXPECT_EQ(attr_of(page, "aria-current"), "page");
  EXPECT_EQ(attr_of(page, "aria-disabled"), "true");
  EXPECT(!is_focusable(page));
  // Separators: a chevron by default, or the given icon, sized by [&>svg]:size-3.5 (14 px).
  u32 separators = 0;
  for (Element* li = list->first; li; li = li->next) {
    if (attr_of(li, "data-slot") != Str("breadcrumb-separator")) continue;
    separators++;
    EXPECT_EQ(attr_of(li, "aria-hidden"), "true");
    EXPECT_EQ(attr_of(li, "role"), "presentation");
    REQUIRE(li->first && li->first->tag == Tag::Icon);
    EXPECT_NEAR(li->first->rect.w(), 14, 0.01);
  }
  EXPECT_EQ(separators, 2);
  // The ellipsis: hidden from assistive technology, a 36 px box around a 16 px icon.
  Element* ellipsis = list->first->next->next->first;
  REQUIRE(ellipsis);
  EXPECT_EQ(attr_of(ellipsis, "data-slot"), "breadcrumb-ellipsis");
  EXPECT_EQ(attr_of(ellipsis, "aria-hidden"), "true");
  EXPECT_NEAR(ellipsis->rect.w(), 36, 0.01);
  EXPECT_NEAR(ellipsis->first->rect.w(), 16, 0.01);
  // Links follow a click and Enter; the target shows them active.
  s.click(link);
  EXPECT_EQ(router.location().path, "/docs/1");
  router.navigate("/");
  s.act();
  s.focus(s.get_by_role(Role::Link, "Docs"));
  s.key(Key::Enter);
  EXPECT_EQ(router.location().path, "/docs/1");
}

TEST(ui_nav_route_breadcrumb_follows_the_matched_routes) {
  Router router(bc::kTable, {.initial = "/docs/42"});
  Screen s;
  nav_errors(s);
  s.mount(NavApp, NavAppProps{&router});
  Element* nav = s.get_by_role(Role::Navigation, "breadcrumb");
  REQUIRE(nav);
  // Home / Docs / Document: the pathless layout has no title.
  Array<Element*> links = s.within(nav).get_all_by_role(Role::Link);
  REQUIRE_EQ(links.len, 3);
  EXPECT_EQ(testing::accessible_name(links[0]).str(), "Home");
  EXPECT_EQ(attr_of(links[0], "href"), "/");
  EXPECT_EQ(testing::accessible_name(links[1]).str(), "Docs");
  EXPECT_EQ(attr_of(links[1], "href"), "/docs");
  EXPECT_EQ(testing::accessible_name(links[2]).str(), "Document");
  EXPECT_EQ(attr_of(links[2], "aria-current"), "page");
  s.click(links[1]);
  EXPECT_EQ(router.location().path, "/docs");
  links = s.within(nav).get_all_by_role(Role::Link);
  REQUIRE_EQ(links.len, 2);
  EXPECT_EQ(attr_of(links[1], "data-slot"), "breadcrumb-page");
  router.navigate("/settings");
  s.act();
  EXPECT_EQ(testing::text_content(nav).str(), "HomeSettings");
  // Steady state: navigating between pages of the same depth allocates nothing.
  for (u32 i = 0; i < 4; i++) {
    router.navigate(i % 2 ? Str("/docs/1") : Str("/docs/2"));
    s.act();
  }
  u64 a0 = heap_alloc_count();
  for (u32 i = 0; i < 6; i++) {
    router.navigate(i % 2 ? Str("/docs/1") : Str("/docs/2"));
    s.act();
  }
  EXPECT_EQ(heap_alloc_count() - a0, 0);
}

// RouteBreadcrumbProps::home: the app's home before routes that are not its children.
Node* HomeCrumbs() {
  return div("", RouteBreadcrumb({.home = use_router()->match("/")}), Outlet());
}
namespace bh {
inline constexpr Route Shell = {.component = HomeCrumbs};  // a pathless layout
inline constexpr Route Overview = {.parent = &Shell, .index = true, .component = CrumbPage, .title = "All components"};
inline constexpr Route Page = {.parent = &Shell, .path = "breadcrumb", .component = CrumbPage, .title = "Breadcrumb"};
inline constexpr const Route* kTable[] = {&Shell, &Overview, &Page};
}  // namespace bh

TEST(ui_nav_route_breadcrumb_home) {
  Router router(bh::kTable, {.initial = "/breadcrumb"});
  Screen s;
  nav_errors(s);
  s.mount(NavApp, NavAppProps{&router});
  Element* nav = s.get_by_role(Role::Navigation, "breadcrumb");
  REQUIRE(nav);
  Array<Element*> links = s.within(nav).get_all_by_role(Role::Link);
  REQUIRE_EQ(links.len, 2);
  EXPECT_EQ(testing::accessible_name(links[0]).str(), "All components");
  EXPECT_EQ(attr_of(links[0], "href"), "/");
  EXPECT_EQ(attr_of(links[1], "aria-current"), "page");
  s.click(links[0]);
  EXPECT_EQ(router.location().path, "/");
  links = s.within(nav).get_all_by_role(Role::Link);
  REQUIRE_EQ(links.len, 1);  // home is the page itself
  EXPECT_EQ(attr_of(links[0], "data-slot"), "breadcrumb-page");
}

// ---------------------------------------------------------------------------------------------
// The gallery's pages

Router* g_nav_gallery_router = nullptr;  // over the gallery's routes; outlives the Screen
Node* NavGallery() { return gallery::Gallery(gallery::GalleryProps{.router = g_nav_gallery_router, .stats = false}); }

TEST(ui_nav_gallery_breadcrumb_page) {
  Router router(gallery::routes::kTable, {.initial = "/breadcrumb"});
  g_nav_gallery_router = &router;
  Screen s({.viewport = {1280, 820}});
  nav_errors(s);
  s.mount(NavGallery);
  Array<Element*> navs = s.get_all_by_role(Role::Navigation, "breadcrumb");
  EXPECT_EQ(navs.len, 6);
  // The routes' trail: the gallery's home, then this page.
  Element* trail = navs.len ? navs.last() : nullptr;
  EXPECT_EQ(testing::text_content(trail).str(), "All componentsBreadcrumb");
  // The ellipsis menu: opens on a press, an item closes it.
  Element* toggle = s.get_by_role(Role::Button, "Toggle menu");
  REQUIRE(toggle);
  s.click(toggle);
  Element* menu = s.get_by_role(Role::Menu);
  REQUIRE(menu);
  EXPECT_EQ(s.within(menu).get_all_by_role(Role::MenuItem).len, 3);
  s.click(s.get_by_role(Role::MenuItem, "Themes"));
  EXPECT(!s.query_by_role(Role::Menu));
  // The dropdown item: Enter opens it with the first item focused, Escape closes it.
  Element* components = s.get_by_role(Role::Button, "Components");
  REQUIRE(components);
  s.focus(components);
  s.key(Key::Enter);
  REQUIRE(s.query_by_role(Role::Menu));
  EXPECT(s.doc.focus == s.get_by_role(Role::MenuItem, "Documentation"));
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT(s.doc.focus == components);
  // A link leaves the page.
  s.click(s.get_all_by_role(Role::Link, "Home")[0]);
  EXPECT_EQ(router.location().path, "/");
  g_nav_gallery_router = nullptr;
}

// ---------------------------------------------------------------------------------------------
// Pagination

// The pages a paginator shows: 0 is an ellipsis.
TEST(ui_nav_pagination_range) {
  struct Case {
    u32 page, count, siblings;
    u32 want[12];
    u32 n;
  } cases[] = {
      {1, 0, 1, {}, 0},
      {3, 5, 1, {1, 2, 3, 4, 5}, 5},
      {4, 7, 1, {1, 2, 3, 4, 5, 6, 7}, 7},
      {1, 10, 1, {1, 2, 3, 4, 5, 0, 10}, 7},
      {4, 10, 1, {1, 2, 3, 4, 5, 0, 10}, 7},
      {5, 10, 1, {1, 0, 4, 5, 6, 0, 10}, 7},
      {7, 10, 1, {1, 0, 6, 7, 8, 9, 10}, 7},
      {10, 10, 1, {1, 0, 6, 7, 8, 9, 10}, 7},
      {10, 20, 2, {1, 0, 8, 9, 10, 11, 12, 0, 20}, 9},
      {0, 10, 1, {1, 2, 3, 4, 5, 0, 10}, 7},    // clamped to the first page
      {99, 10, 1, {1, 0, 6, 7, 8, 9, 10}, 7},   // and to the last
  };
  for (const Case& c : cases) {
    u32 out[16];
    u32 n = pagination_range(c.page, c.count, c.siblings, out, 16);
    bool same = n == c.n;
    for (u32 i = 0; same && i < n; i++) same = out[i] == c.want[i];
    EXPECTF(same, "page %u of %u, siblings %u: %u entries", c.page, c.count, c.siblings, n);
  }
  // As many entries wherever the page is (the links do not jump around).
  for (u32 page = 1; page <= 30; page++) {
    u32 out[16];
    EXPECT_EQ(pagination_range(page, 30, 1, out, 16), 7);
  }
}

// At the end of the u32 range the page arithmetic must not wrap (the loop to the last page never
// ended), and huge sibling counts stay bounded by the capacity.
TEST(ui_nav_pagination_range_at_the_u32_limit) {
  constexpr u32 kMax = 0xFFFFFFFFu;
  u32 out[16];
  u32 n = pagination_range(kMax - 3, kMax, 1, out, 16);
  u32 want[] = {1, 0, kMax - 4, kMax - 3, kMax - 2, kMax - 1, kMax};
  REQUIRE_EQ(n, 7);
  for (u32 i = 0; i < n; i++) EXPECT_EQ(out[i], want[i]);
  n = pagination_range(1, kMax, 1, out, 16);
  REQUIRE_EQ(n, 7);
  EXPECT_EQ(out[4], 5u);
  EXPECT_EQ(out[6], kMax);
  n = pagination_range(kMax / 2, kMax, 1, out, 16);
  REQUIRE_EQ(n, 7);
  EXPECT_EQ(out[3], kMax / 2);
  EXPECT_EQ(out[6], kMax);
  // More siblings than the capacity: the first cap pages, quickly.
  EXPECT_EQ(pagination_range(5, kMax, kMax / 2, out, 16), 16);
  EXPECT_EQ(out[15], 16u);
  EXPECT_EQ(pagination_range(kMax, kMax, kMax, out, 16), 16);
  EXPECT_EQ(pagination_range(3, 9, 1, out, 0), 0);
}

// on_change unmounting the paginator: the callback still reads its own captures afterwards.
static StateHandle<bool> g_pg_shown;
static Screen* g_pg_screen = nullptr;
static u64 g_pg_seen = 0;
Node* PgUnmountApp() {
  g_pg_shown = use_state(true);
  Node* pager = !g_pg_shown.get() ? nullptr
                                  : Paginator({.page = 2,
                                                   .count = 5,
                                                   .on_change =
                                                       [tag = u64(40)](u32 page) {
                                                         g_pg_shown.set(false);
                                                         g_pg_screen->act();
                                                         g_pg_seen = tag + page;
                                                       }});
  return div("p-4", pager, el(Tag::Button, "", "After"));
}

TEST(ui_nav_pagination_on_change_unmounts_the_paginator) {
  Screen s;
  nav_errors(s);
  g_pg_screen = &s;
  g_pg_seen = 0;
  s.mount(PgUnmountApp);
  s.click(s.get_by_role(Role::Link, "Go to next page"));
  EXPECT_EQ(g_pg_seen, 43u);
  EXPECT(!s.query_by_role(Role::Navigation, "pagination"));
  s.focus(s.get_by_role(Role::Button, "After"));
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "After"));
  g_pg_screen = nullptr;
}

static u32 g_page = 1;
static StateHandle<u32> g_paged_state;
Node* PagedList() {
  StateHandle<u32> page = use_state(1u);
  g_page = page.get();
  g_paged_state = page;
  return div("p-4", Paginator({.page = page.get(), .count = 10, .on_change = [page](u32 n) { page.set(n); }}));
}

TEST(ui_nav_pagination_structure_and_navigation) {
  Screen s;
  nav_errors(s);
  s.mount(PagedList);
  Element* nav = s.get_by_role(Role::Navigation, "pagination");
  REQUIRE(nav);
  EXPECT_EQ(attr_of(nav, "data-slot"), "pagination");
  Element* list = s.within(nav).get_by_role(Role::List);
  REQUIRE(list);
  EXPECT_EQ(attr_of(list, "data-slot"), "pagination-content");
  Element* prev = s.get_by_role(Role::Link, "Go to previous page");
  Element* next = s.get_by_role(Role::Link, "Go to next page");
  REQUIRE(prev && next);
  EXPECT(!is_focusable(prev));  // the first page: disabled
  EXPECT_EQ(attr_of(prev, "aria-disabled"), "true");
  EXPECT(is_tabbable(next));
  Element* one = s.get_by_role(Role::Link, "1");
  Element* two = s.get_by_role(Role::Link, "2");
  REQUIRE(one && two);
  EXPECT_EQ(attr_of(one, "aria-current"), "page");
  EXPECT_EQ(attr_of(one, "data-active"), "true");
  EXPECT_EQ(attr_of(one, "data-slot"), "pagination-link");
  EXPECT_EQ(one->style->layout.border[0], 1);  // outline
  EXPECT_EQ(two->style->layout.border[0], 0);  // ghost
  EXPECT_NEAR(two->rect.w(), 32, 0.01);        // size icon (size-8)
  EXPECT_EQ(s.within(nav).get_all_by_role(Role::Link).len, 8);  // previous, 1 to 5, 10, next (the ellipsis is hidden)
  Rect pb = s.box(prev);
  s.click_at({(pb.x0 + pb.x1) * 0.5f, (pb.y0 + pb.y1) * 0.5f});  // disabled:pointer-events-none: nothing happens
  EXPECT_EQ(g_page, 1);
  s.click(s.get_by_role(Role::Link, "3"));
  EXPECT_EQ(g_page, 3);
  EXPECT_EQ(attr_of(s.get_by_role(Role::Link, "3"), "aria-current"), "page");
  EXPECT(find_attr(s.get_by_role(Role::Link, "1"), "aria-current") == nullptr);
  s.click(s.get_by_role(Role::Link, "Go to next page"));
  EXPECT_EQ(g_page, 4);
  // The links keep their places and are relabeled: the focus follows the page a link activated.
  Element* five = s.get_by_role(Role::Link, "5");
  s.focus(five);
  s.key(Key::Enter);
  EXPECT_EQ(g_page, 5);
  EXPECT_EQ(testing::accessible_name(five).str(), "6");
  EXPECT(s.doc.focus == s.get_by_role(Role::Link, "5"));
  EXPECT_EQ(attr_of(s.doc.focus, "aria-current"), "page");
  // Page 5 of 10: 1 ... 4 5 6 ... 10.
  u32 ellipses = 0;
  for (Element* li = list->first; li; li = li->next) {
    if (li->first && attr_of(li->first, "data-slot") == Str("pagination-ellipsis")) {
      EXPECT_NEAR(li->first->rect.w(), five->rect.w(), 0.01);
      ellipses++;
    }
  }
  EXPECT_EQ(ellipses, 2);
  // Previous and Next keep the focus, until they become disabled: then it moves to the current page.
  s.focus(next);
  s.key(Key::Enter);
  EXPECT_EQ(g_page, 6);
  EXPECT(s.doc.focus == next);
  g_paged_state.set(9u);
  s.act();
  s.focus(next);
  s.key(Key::Enter);
  EXPECT_EQ(g_page, 10);
  EXPECT(!is_focusable(next));
  EXPECT(is_focusable(prev));
  EXPECT(s.doc.focus == s.get_by_role(Role::Link, "10"));
  // Steady state: page changes that keep the shape (the ellipses where they were) only relabel
  // the links and allocate nothing.
  for (u32 i = 0; i < 4; i++) {
    g_paged_state.set(i % 2 ? 5u : 6u);
    s.act();
  }
  u64 a0 = heap_alloc_count();
  for (u32 i = 0; i < 6; i++) {
    g_paged_state.set(i % 2 ? 5u : 6u);
    s.act();
  }
  EXPECT_EQ(heap_alloc_count() - a0, 0);
  EXPECT_EQ(g_page, 5);
}

// Under dir="rtl" the paginator mirrors: Previous at the right, the pages counting leftward, Next
// at the left, and the chevrons turned to point the way they go.
static bool g_pg_rtl = false;
Node* DirPaginator() { return div("p-4", Paginator({.page = 3, .count = 10}))->attr("dir", g_pg_rtl ? Str("rtl") : Str("ltr")); }

TEST(ui_nav_pagination_mirrors_right_to_left) {
  for (u32 rtl = 0; rtl < 2; rtl++) {
    g_pg_rtl = rtl;
    Screen s;
    nav_errors(s);
    s.mount(DirPaginator);
    Element* prev = s.get_by_role(Role::Link, "Go to previous page");
    Element* next = s.get_by_role(Role::Link, "Go to next page");
    Element* one = s.get_by_role(Role::Link, "1");
    Element* two = s.get_by_role(Role::Link, "2");
    REQUIRE(prev && next && one && two && prev->first && next->last);
    Rect p = s.box(prev), a = s.box(one), b = s.box(two), n = s.box(next);
    if (rtl) EXPECTF(p.x0 >= a.x1 && a.x0 >= b.x1 && b.x0 >= n.x1, "rtl: previous %g, 1 %g, 2 %g, next %g", (f64)p.x0, (f64)a.x0, (f64)b.x0, (f64)n.x0);
    else EXPECTF(p.x1 <= a.x0 && a.x1 <= b.x0 && b.x1 <= n.x0, "ltr: previous %g, 1 %g, 2 %g, next %g", (f64)p.x0, (f64)a.x0, (f64)b.x0, (f64)n.x0);
    REQUIRE(prev->first->tag == Tag::Icon && next->last->tag == Tag::Icon);
    EXPECT_NEAR(prev->first->style->transform.rotate, rtl ? 180 : 0, 0.01);
    EXPECT_NEAR(next->last->style->transform.rotate, rtl ? 180 : 0, 0.01);
  }
  g_pg_rtl = false;
}

TEST(ui_nav_gallery_pagination_page) {
  Router router(gallery::routes::kTable, {.initial = "/pagination"});
  g_nav_gallery_router = &router;
  Screen s({.viewport = {1280, 820}});
  nav_errors(s);
  s.mount(NavGallery);
  EXPECT_EQ(s.get_all_by_role(Role::Navigation, "pagination").len, 2);
  // the registry's demo: page 2 is the current one.
  Element* demo = s.get_all_by_role(Role::Navigation, "pagination")[0];
  EXPECT_EQ(attr_of(s.within(demo).get_by_role(Role::Link, "2"), "aria-current"), "page");
  s.click(s.within(demo).get_by_role(Role::Link, "Go to next page"));
  EXPECT_EQ(attr_of(s.within(demo).get_by_role(Role::Link, "3"), "aria-current"), "page");
  // The list moves to its next page.
  Element* items = s.get_by_test_id("paginated-list");
  REQUIRE(items);
  EXPECT(s.within(items).query_by_text("v2.48.0"));
  Element* pager = s.get_all_by_role(Role::Navigation, "pagination")[1];
  s.click(s.within(pager).get_by_role(Role::Link, "Go to next page"));
  EXPECT(!s.within(items).query_by_text("v2.48.0"));
  EXPECT(s.within(items).query_by_text("v2.42.0"));
  g_nav_gallery_router = nullptr;
}

// ---------------------------------------------------------------------------------------------
// Navigation Menu

static u32 g_nm_selects = 0, g_nm_changes = 0;
static bool g_nm_keep_open = false;
static String g_nm_value;  // the value is borrowed for the call only

struct NmAppProps {
  bool viewport = false;
  bool indicator = false;
  bool align_trigger = false;
  bool operator==(const NmAppProps&) const = default;
};

static Node* nm_link(Str label) {
  return el(Tag::Li, "",
               NavigationMenuLink({.href = "#",
                                   .on_select =
                                       [](Event& e) {
                                         g_nm_selects++;
                                         if (g_nm_keep_open) e.prevent_default();
                                       }},
                                  label));
}

// Parts that change on their own (the menu does not render again): the first trigger's label
// widens, the second item's content gains a row.
static StateHandle<bool> g_nm_wide, g_nm_rows;
Node* NmOneLabel() {
  g_nm_wide = use_state(false);
  return el(Tag::Span, "", g_nm_wide.get() ? Str("One with a longer label") : Str("One"));
}
Node* NmTwoRows() {
  g_nm_rows = use_state(false);
  return el(Tag::Ul, "grid w-[200px] gap-2", nm_link("2a"), nm_link("2b"), g_nm_rows.get() ? nm_link("2c") : nullptr);
}

Node* NmApp(const NmAppProps& p) {
  auto link = [&](Str label) { return nm_link(label); };
  return div(
      "flex flex-col items-start p-4",
      NavigationMenu({.on_value_change =
                          [](Str v) {
                            g_nm_value = String(v);
                            g_nm_changes++;
                          },
                      .viewport = p.viewport,
                      .viewport_align = p.align_trigger ? NavigationMenuViewportAlign::Trigger : NavigationMenuViewportAlign::Start},
                     NavigationMenuList({},
                         NavigationMenuItem({.value = "one"}, NavigationMenuTrigger({}, component(NmOneLabel)),
                                            NavigationMenuContent({}, el(Tag::Ul, "grid w-[300px] gap-2", link("1a"), link("1b"), link("1c")))),
                         NavigationMenuItem({.value = "two"}, NavigationMenuTrigger({}, "Two"),
                                            NavigationMenuContent({}, component(NmTwoRows))),
                         NavigationMenuItem({}, NavigationMenuLink({.href = "/docs", .classes = kNavigationMenuTriggerStyle}, "Docs")),
                         NavigationMenuItem({.value = "three"}, NavigationMenuTrigger({}, "Three"),
                                            NavigationMenuContent({}, el(Tag::Ul, "grid w-[250px] gap-2", link("3a")))),
                         p.indicator ? NavigationMenuIndicator() : nullptr)),
      el(Tag::Button, "mt-[400px]", "Outside"));
}

// The content element around a link of it.
Element* nm_content(Element* el) {
  for (; el; el = el->parent)
    if (attr_of(el, "data-slot") == Str("navigation-menu-content")) return el;
  return nullptr;
}
bool nm_open(Element* trigger) { return attr_of(trigger, "data-state") == Str("open"); }
// The elements under root with a data-slot (the first, and how many).
Element* nm_slot(Element* root, Str slot, u32* count = nullptr) {
  Element* found = nullptr;
  u32 n = 0;
  for (Element* el = root; el;) {
    if (attr_of(el, "data-slot") == slot) {
      if (!found) found = el;
      n++;
    }
    if (el->first) {
      el = el->first;
      continue;
    }
    while (el != root && !el->next) el = el->parent;
    if (el == root) break;
    el = el->next;
  }
  if (count) *count = n;
  return found;
}

TEST(ui_nav_navigation_menu_structure_and_click) {
  Screen s;
  nav_errors(s);
  g_nm_changes = 0;
  s.mount(NmApp, NmAppProps{});
  Element* nav = s.get_by_role(Role::Navigation, "Main");
  REQUIRE(nav);
  EXPECT_EQ(attr_of(nav, "data-slot"), "navigation-menu");
  EXPECT_EQ(attr_of(nav, "data-orientation"), "horizontal");
  EXPECT_EQ(attr_of(nav, "data-viewport"), "false");
  Element* list = s.within(nav).get_by_role(Role::List);
  REQUIRE(list);
  EXPECT_EQ(attr_of(list, "data-slot"), "navigation-menu-list");
  EXPECT_EQ(s.within(list).get_all_by_role(Role::ListItem).len, 4);
  Element* one = s.get_by_role(Role::Button, "One");
  REQUIRE(one);
  EXPECT_EQ(attr_of(one, "data-slot"), "navigation-menu-trigger");
  EXPECT_EQ(attr_of(one, "aria-expanded"), "false");
  EXPECT_EQ(attr_of(one, "data-state"), "closed");
  EXPECT(!s.query_by_role(Role::Link, "1a"));
  // A click opens the item: its content below the trigger, labelled by it.
  s.click(one);
  EXPECT_EQ(attr_of(one, "aria-expanded"), "true");
  EXPECT(nm_open(one));
  EXPECT_EQ(g_nm_value.str(), "one");
  EXPECT_EQ(g_nm_changes, 1);
  Element* content = nm_content(s.get_by_role(Role::Link, "1a"));
  REQUIRE(content);
  EXPECT_EQ(attr_of(content, "data-state"), "open");
  EXPECT_EQ(attr_of(content, "id"), attr_of(one, "aria-controls"));
  EXPECT_EQ(attr_of(content, "aria-labelledby"), attr_of(one, "id"));
  EXPECT(find_attr(content, "data-motion") == nullptr);  // opened from closed: no direction
  EXPECT(s.box(content).y0 >= s.box(one).y1);
  EXPECT_NEAR(s.box(content).x0, s.box(one).x0, 0.5);  // under its item
  // Another click closes it, and it stays closed under the pointer until the pointer leaves.
  s.click(one);
  EXPECT(!nm_open(one));
  EXPECT(!s.query_by_role(Role::Link, "1a"));
  EXPECT_EQ(g_nm_value.str(), "");
  Rect b = s.box(one);
  s.pointer_move({(b.x0 + b.x1) * 0.5f + 3, (b.y0 + b.y1) * 0.5f});
  s.advance(400);
  EXPECT(!nm_open(one));
  s.unhover();
  s.advance(400);
  s.hover(one);
  s.advance(250);
  EXPECT(nm_open(one));
  // A press outside closes it.
  s.click(s.get_by_role(Role::Button, "Outside"));
  EXPECT(!nm_open(one));
  EXPECT(!s.query_by_role(Role::Link, "1a"));
  // A press on the open item's trigger toggles it closed: it is no press outside (which would
  // close it before the click opened it again). Opened with the keyboard, the pointer elsewhere.
  s.advance(400);
  s.focus(one);
  s.key(Key::Enter);
  EXPECT(nm_open(one));
  s.click(one);
  EXPECT(!nm_open(one));
}

TEST(ui_nav_navigation_menu_hover_delays) {
  Screen s;
  nav_errors(s);
  s.mount(NmApp, NmAppProps{});
  Element* one = s.get_by_role(Role::Button, "One");
  Element* two = s.get_by_role(Role::Button, "Two");
  REQUIRE(one && two);
  // Hovering opens after delay_ms (200).
  s.hover(one);
  s.advance(150);
  EXPECT(!nm_open(one));
  s.advance(100);
  EXPECT(nm_open(one));
  // While open, another trigger opens at once.
  s.hover(two);
  EXPECT(nm_open(two));
  EXPECT(!nm_open(one));
  // The pointer reaching the content keeps it open; leaving it closes it 150 ms later.
  s.hover(s.get_by_role(Role::Link, "2a"));
  s.advance(300);
  EXPECT(nm_open(two));
  s.pointer_move({900, 700});
  s.advance(100);
  EXPECT(nm_open(two));
  s.advance(100);
  EXPECT(!nm_open(two));
  // Just closed (within skip_delay_ms): hovering opens at once.
  s.hover(one);
  EXPECT(nm_open(one));
  // Closed for longer: the delay again.
  s.pointer_move({900, 700});
  s.advance(200);
  EXPECT(!nm_open(one));
  s.advance(400);
  s.hover(two);
  EXPECT(!nm_open(two));
  s.advance(250);
  EXPECT(nm_open(two));
  // Pointer moves over an open item re-render nothing and allocate nothing.
  Element* link = s.get_by_role(Role::Link, "2b");
  Rect lb = s.box(link), tb = s.box(two);
  for (u32 i = 0; i < 4; i++) {
    s.pointer_move({lb.x0 + 4 + (f32)i, (lb.y0 + lb.y1) * 0.5f});
    s.pointer_move({tb.x0 + 4 + (f32)i, (tb.y0 + tb.y1) * 0.5f});
  }
  u64 a0 = heap_alloc_count();
  for (u32 i = 0; i < 8; i++) {
    s.pointer_move({lb.x0 + 4 + (f32)i, (lb.y0 + lb.y1) * 0.5f});
    s.pointer_move({tb.x0 + 4 + (f32)i, (tb.y0 + tb.y1) * 0.5f});
  }
  EXPECT_EQ(heap_alloc_count() - a0, 0);
  EXPECT(nm_open(two));
}

TEST(ui_nav_navigation_menu_keyboard) {
  Screen s;
  nav_errors(s);
  s.mount(NmApp, NmAppProps{});
  Element* one = s.get_by_role(Role::Button, "One");
  Element* two = s.get_by_role(Role::Button, "Two");
  Element* three = s.get_by_role(Role::Button, "Three");
  Element* docs = s.get_by_role(Role::Link, "Docs");
  REQUIRE(one && two && three && docs);
  // The arrow keys, Home and End move among the triggers and links, without wrapping.
  s.focus(one);
  s.key(Key::Right);
  EXPECT(s.doc.focus == two);
  s.key(Key::Right);
  EXPECT(s.doc.focus == docs);
  s.key(Key::Right);
  EXPECT(s.doc.focus == three);
  s.key(Key::Right);
  EXPECT(s.doc.focus == three);
  s.key(Key::Home);
  EXPECT(s.doc.focus == one);
  s.key(Key::End);
  EXPECT(s.doc.focus == three);
  s.key(Key::Left);
  EXPECT(s.doc.focus == docs);
  // Enter opens; ArrowDown enters the content, where the arrow keys move between the links.
  s.focus(one);
  s.key(Key::Enter);
  EXPECT(nm_open(one));
  EXPECT(s.doc.focus == one);
  s.key(Key::Down);
  EXPECT(s.doc.focus == s.get_by_role(Role::Link, "1a"));
  s.key(Key::Down);
  EXPECT(s.doc.focus == s.get_by_role(Role::Link, "1b"));
  s.key(Key::Up);
  s.key(Key::Up);
  EXPECT(s.doc.focus == s.get_by_role(Role::Link, "1a"));
  s.key(Key::End);
  EXPECT(s.doc.focus == s.get_by_role(Role::Link, "1c"));
  // Tab leaves the content for the next trigger (the menu stays open), Shift+Tab comes back.
  s.tab();
  EXPECT(s.doc.focus == two);
  EXPECT(nm_open(one));
  s.tab(true);
  EXPECT(s.doc.focus == s.get_by_role(Role::Link, "1c"));
  // Escape closes it and gives the focus back to the trigger.
  s.key(Key::Escape);
  EXPECT(!nm_open(one));
  EXPECT(s.doc.focus == one);
  // Space toggles; ArrowDown on a closed trigger moves to the next item.
  s.key(Key::Space);
  EXPECT(nm_open(one));
  s.key(Key::Space);
  EXPECT(!nm_open(one));
  s.key(Key::Down);
  EXPECT(s.doc.focus == two);
  // Escape keeps the item closed under a resting pointer.
  s.hover(two);
  s.advance(250);
  EXPECT(nm_open(two));
  s.key(Key::Escape);
  EXPECT(!nm_open(two));
  Rect b = s.box(two);
  s.pointer_move({(b.x0 + b.x1) * 0.5f + 3, (b.y0 + b.y1) * 0.5f});
  s.advance(400);
  EXPECT(!nm_open(two));
}

TEST(ui_nav_navigation_menu_links_and_focus) {
  Screen s;
  nav_errors(s);
  s.mount(NmApp, NmAppProps{});
  Element* one = s.get_by_role(Role::Button, "One");
  REQUIRE(one);
  // A selected link closes the menu; the focus goes back to the trigger.
  g_nm_selects = 0;
  s.click(one);
  s.click(s.get_by_role(Role::Link, "1b"));
  EXPECT_EQ(g_nm_selects, 1);
  EXPECT(!nm_open(one));
  EXPECT(s.doc.focus == one);
  // on_select can keep it open. (Within skip_delay_ms of closing, the pointer reaching a trigger
  // opens it at once and a click then toggles it closed, like the reference: wait it out.)
  g_nm_keep_open = true;
  s.advance(400);
  s.click(one);
  s.click(s.get_by_role(Role::Link, "1b"));
  EXPECT_EQ(g_nm_selects, 2);
  EXPECT(nm_open(one));
  g_nm_keep_open = false;
  // The focus leaving the menu closes it; moving within the menu does not.
  s.focus(s.get_by_role(Role::Link, "Docs"));
  EXPECT(nm_open(one));
  s.focus(s.get_by_role(Role::Button, "Outside"));
  EXPECT(!nm_open(one));
  // Switching items (the pointer moving to another trigger while one is open): the content
  // entering slides in from the side of the previous item.
  s.advance(400);
  s.click(one);
  EXPECT(nm_open(one));
  s.hover(s.get_by_role(Role::Button, "Two"));
  EXPECT_EQ(attr_of(nm_content(s.get_by_role(Role::Link, "2a")), "data-motion"), "from-end");
  s.hover(one);
  EXPECT_EQ(attr_of(nm_content(s.get_by_role(Role::Link, "1a")), "data-motion"), "from-start");
  s.hover(s.get_by_role(Role::Button, "Three"));
  EXPECT_EQ(attr_of(nm_content(s.get_by_role(Role::Link, "3a")), "data-motion"), "from-end");
  // Like the reference, a click on the trigger the pointer opened toggles it closed.
  s.click(s.get_by_role(Role::Button, "Three"));
  EXPECT(!nm_open(s.get_by_role(Role::Button, "Three")));
}

TEST(ui_nav_navigation_menu_link_focus_visible_ring) {
  auto ring_spread = [](const Style* st) -> f32 {
    if (!st || !st->shadows) return 0.f;
    for (u16 i = 0; i < st->shadows->count; ++i) {
      const Shadow& sh = st->shadows->layers[i];
      if (sh.source == ShadowFromRing && sh.spread > 0 && sh.color.a > 0) return sh.spread;
    }
    return 0.f;
  };
  for (u32 vp = 0; vp < 2; ++vp) {
    Screen s;
    nav_errors(s);
    s.mount(NmApp, NmAppProps{.viewport = vp != 0});
    Element* one = s.get_by_role(Role::Button, "One");
    REQUIRE(one);
    s.tab();
    REQUIRE(s.doc.focus == one);
    s.key(Key::Enter);
    REQUIRE(nm_open(one));
    s.key(Key::Down);
    Element* link = s.get_by_role(Role::Link, "1a");
    REQUIRE(link && s.doc.focus == link);
    EXPECTF(ring_spread(link->style) == 1.f, "viewport=%u missing focus-visible ring", vp);
    // Pointer click focuses without focus-visible: ring remains off.
    g_nm_keep_open = true;
    s.click(link);
    g_nm_keep_open = false;
    REQUIRE(s.doc.focus == link);
    EXPECT_EQ(ring_spread(link->style), 0.f);
  }
  // Explicit focus-visible outline on a link inside NavigationMenuContent is not suppressed either.
  Screen s;
  nav_errors(s);
  s.mount(+[]() {
    return NavigationMenu({},
        NavigationMenuList({},
            NavigationMenuItem({.value = "one"}, NavigationMenuTrigger({}, "One"),
                NavigationMenuContent({},
                    NavigationMenuLink({.href = "#", .classes = "focus-visible:outline-1 focus-visible:outline-solid"},
                                       "Outlined")))));
  });
  s.tab();
  s.key(Key::Enter);
  s.key(Key::Down);
  Element* outlined = s.get_by_role(Role::Link, "Outlined");
  REQUIRE(outlined && s.doc.focus == outlined);
  EXPECT_EQ(ring_spread(outlined->style), 1.f);
  EXPECT_EQ(outlined->style->outline_style, LineStyle::Solid);
  EXPECT_EQ(outlined->style->outline_width, 1.f);
}

// The content leaving animates out toward the side of the item opened.
TEST(ui_nav_navigation_menu_leaving_content_animates) {
  Screen s({.animate = true});
  nav_errors(s);
  s.mount(NmApp, NmAppProps{});
  s.click(s.get_by_role(Role::Button, "One"));
  s.advance(400);
  s.hover(s.get_by_role(Role::Button, "Two"));
  s.advance(16);
  Element* leaving = nm_content(s.query_by_text("1a"));
  REQUIRE(leaving);
  EXPECT_EQ(attr_of(leaving, "data-state"), "closed");
  EXPECT_EQ(attr_of(leaving, "data-motion"), "to-start");
  s.advance(400);
  EXPECT(!s.query_by_text("1a"));
}

TEST(ui_nav_navigation_menu_viewport_and_indicator) {
  Screen s;
  nav_errors(s);
  s.mount(NmApp, NmAppProps{.viewport = true, .indicator = true});
  Element* nav = s.get_by_role(Role::Navigation, "Main");
  Element* list = s.within(nav).get_by_role(Role::List);
  Element* one = s.get_by_role(Role::Button, "One");
  Element* two = s.get_by_role(Role::Button, "Two");
  REQUIRE(nav && list && one && two);
  EXPECT_EQ(attr_of(nav, "data-viewport"), "true");
  EXPECT(!nm_slot(nav, "navigation-menu-viewport"));
  s.click(two);
  Element* content = nm_content(s.get_by_role(Role::Link, "2a"));
  REQUIRE(content);
  u32 viewports = 0;
  Element* viewport = nm_slot(nav, "navigation-menu-viewport", &viewports);
  REQUIRE(viewport);
  EXPECT_EQ(viewports, 1u);
  EXPECT_EQ(attr_of(viewport, "data-state"), "open");
  EXPECT_EQ(attr_of(viewport, "aria-hidden"), "true");
  EXPECT(!nm_slot(viewport, "navigation-menu-content"));  // the content stays in its item (Tab order)
  // Sized to the content, below the list at its start (not under the item); the content over it.
  EXPECT_NEAR(viewport->rect.w(), content->rect.w(), 0.01);
  EXPECT_NEAR(viewport->rect.h(), content->rect.h(), 0.01);
  EXPECT(content->rect.w() > 200);
  EXPECT_NEAR(s.box(viewport).x0, s.box(list).x0, 0.5);
  EXPECT(s.box(viewport).y0 >= s.box(list).y1);
  EXPECT_NEAR(s.box(content).x0, s.box(viewport).x0 + 1, 0.5);  // inside a frame with the viewport's border
  EXPECT_NEAR(s.box(content).y0, s.box(viewport).y0 + 1, 0.5);
  // The indicator under the open trigger.
  Element* indicator = nullptr;
  for (Element* el = list->first; el; el = el->next)
    if (attr_of(el, "data-slot") == Str("navigation-menu-indicator")) indicator = el;
  REQUIRE(indicator);
  EXPECT_EQ(attr_of(indicator, "data-state"), "visible");
  EXPECT_NEAR(s.box(indicator).x0, s.box(two).x0, 0.5);
  EXPECT_NEAR(s.box(indicator).w(), s.box(two).w(), 0.5);
  EXPECT(s.box(indicator).y0 >= s.box(two).y1 - 0.5);
  // Switching: the same viewport, sized to the new content, which enters from the end.
  Element* three = s.get_by_role(Role::Button, "Three");
  s.hover(three);
  Element* c3 = nm_content(s.get_by_role(Role::Link, "3a"));
  REQUIRE(c3);
  EXPECT_EQ(attr_of(c3, "data-motion"), "from-end");
  EXPECT(nm_slot(nav, "navigation-menu-viewport", &viewports) == viewport);
  EXPECT_EQ(viewports, 1u);
  EXPECT_EQ(attr_of(viewport, "data-state"), "open");
  EXPECT_NEAR(viewport->rect.w(), c3->rect.w(), 0.01);
  EXPECT_NEAR(viewport->rect.h(), c3->rect.h(), 0.01);
  EXPECT(!s.query_by_role(Role::Link, "2a"));
  EXPECT_NEAR(s.box(indicator).x0, s.box(three).x0, 0.5);
  EXPECT_NEAR(s.box(indicator).w(), s.box(three).w(), 0.5);
  // Escape closes both.
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::Link, "3a"));
  EXPECT(!nm_slot(nav, "navigation-menu-viewport"));
  bool shown = false;
  for (Element* el = list->first; el; el = el->next) shown = shown || attr_of(el, "data-slot") == Str("navigation-menu-indicator");
  EXPECT(!shown);
}

// One viewport for the whole menu: switching items morphs its size instead of closing one and
// opening another, and the content it shows is clipped to it while it morphs.
TEST(ui_nav_navigation_menu_viewport_morphs_between_items) {
  Screen s({.animate = true});
  nav_errors(s);
  s.mount(NmApp, NmAppProps{.viewport = true});
  Element* nav = s.get_by_role(Role::Navigation, "Main");
  Element* one = s.get_by_role(Role::Button, "One");
  Element* two = s.get_by_role(Role::Button, "Two");
  REQUIRE(nav && one && two);
  s.hover(one);
  s.advance(250);
  EXPECT(nm_open(one));
  s.advance(400);
  Element* viewport = nm_slot(nav, "navigation-menu-viewport");
  Element* c1 = nm_content(s.get_by_role(Role::Link, "1a"));
  REQUIRE(viewport && c1);
  f32 w1 = c1->rect.w(), h1 = c1->rect.h();
  EXPECT_NEAR(viewport->rect.w(), w1, 0.01);
  EXPECT_NEAR(viewport->rect.h(), h1, 0.01);
  // The pointer moves to Two: the same viewport stays open and morphs to Two's content.
  s.hover(two);
  s.advance(16);
  EXPECT(nm_open(two));
  u32 viewports = 0;
  EXPECT(nm_slot(nav, "navigation-menu-viewport", &viewports) == viewport);
  EXPECT_EQ(viewports, 1u);
  EXPECT_EQ(attr_of(viewport, "data-state"), "open");
  Element* c2 = nm_content(s.get_by_role(Role::Link, "2a"));
  REQUIRE(c2);
  f32 w2 = c2->rect.w(), h2 = c2->rect.h();
  REQUIRE(w2 < w1 - 50 && h2 < h1 - 10);
  s.advance(100);
  f32 w = viewport->rect.w(), h = viewport->rect.h();
  EXPECTF(w < w1 - 1 && w > w2 + 1, "mid-morph width %g between %g and %g", (f64)w, (f64)w2, (f64)w1);
  EXPECTF(h < h1 - 1 && h > h2 + 1, "mid-morph height %g between %g and %g", (f64)h, (f64)h2, (f64)h1);
  EXPECT_NEAR(c2->parent->rect.w(), w, 0.5);  // the frame clipping the content morphs along
  EXPECT_NEAR(c2->parent->rect.h(), h, 0.5);
  // The content left slides out, inert and hidden from assistive technology.
  Element* left = nm_content(s.query_by_text("1a"));
  REQUIRE(left);
  EXPECT_EQ(attr_of(left, "data-state"), "closed");
  EXPECT_EQ(attr_of(left, "data-motion"), "to-start");
  EXPECT(find_attr(left, "inert"));
  EXPECT_EQ(attr_of(left, "aria-hidden"), "true");
  EXPECT(!s.query_by_role(Role::Link, "1a"));
  s.advance(100);  // 216 ms into the 300 ms morph: not there yet
  w = viewport->rect.w();
  EXPECTF(w > w2 + 1, "late-morph width %g above %g", (f64)w, (f64)w2);
  s.advance(300);
  EXPECT_NEAR(viewport->rect.w(), w2, 0.01);
  EXPECT_NEAR(viewport->rect.h(), h2, 0.01);
  EXPECT(!s.query_by_text("1a"));
  // And back: it grows to One's content.
  s.hover(one);
  s.advance(100);
  w = viewport->rect.w();
  EXPECTF(w < w1 - 1 && w > w2 + 1, "mid-morph width %g between %g and %g", (f64)w, (f64)w2, (f64)w1);
  s.advance(400);
  EXPECT(nm_slot(nav, "navigation-menu-viewport", &viewports) == viewport);
  EXPECT_EQ(viewports, 1u);
  EXPECT_NEAR(viewport->rect.w(), w1, 0.01);
  EXPECT_NEAR(viewport->rect.h(), h1, 0.01);
  // Closing: the viewport animates out, then leaves.
  s.pointer_move({900, 700});
  s.advance(200);
  EXPECT(!nm_open(one));
  s.advance(600);
  EXPECT(!nm_slot(nav, "navigation-menu-viewport"));
  // Opening afresh: the viewport takes the content's size at once (no morph from the last one).
  s.advance(400);
  s.hover(two);
  s.advance(250);
  EXPECT(nm_open(two));
  viewport = nm_slot(nav, "navigation-menu-viewport");
  REQUIRE(viewport);
  EXPECT_NEAR(viewport->rect.w(), w2, 0.01);
  EXPECT_NEAR(viewport->rect.h(), h2, 0.01);
}

// The keyboard switches items in the same viewport; Tab goes through the open content in tree
// order and skips the content leaving.
TEST(ui_nav_navigation_menu_viewport_keyboard) {
  Screen s({.animate = true});
  nav_errors(s);
  s.mount(NmApp, NmAppProps{.viewport = true});
  Element* nav = s.get_by_role(Role::Navigation, "Main");
  Element* one = s.get_by_role(Role::Button, "One");
  Element* two = s.get_by_role(Role::Button, "Two");
  Element* docs = s.get_by_role(Role::Link, "Docs");
  REQUIRE(nav && one && two && docs);
  s.focus(one);
  s.key(Key::Enter);
  EXPECT(nm_open(one));
  s.advance(400);
  Element* viewport = nm_slot(nav, "navigation-menu-viewport");
  REQUIRE(viewport);
  f32 w1 = viewport->rect.w();
  s.key(Key::Right);
  EXPECT(s.doc.focus == two);
  EXPECT(nm_open(one));  // moving the focus among the triggers opens nothing
  s.key(Key::Enter);
  EXPECT(nm_open(two));
  EXPECT(!nm_open(one));
  s.advance(100);
  u32 viewports = 0;
  EXPECT(nm_slot(nav, "navigation-menu-viewport", &viewports) == viewport);
  EXPECT_EQ(viewports, 1u);
  EXPECT(viewport->rect.w() < w1 - 1);
  // Shift+Tab skips the content leaving (before Two in the tree).
  s.tab(true);
  EXPECT(s.doc.focus == one);
  s.tab();
  EXPECT(s.doc.focus == two);
  s.key(Key::Down);
  EXPECT(s.doc.focus == s.get_by_role(Role::Link, "2a"));
  s.tab();
  EXPECT(s.doc.focus == s.get_by_role(Role::Link, "2b"));
  s.tab();
  EXPECT(s.doc.focus == docs);
  EXPECT(nm_open(two));
  s.tab(true);
  EXPECT(s.doc.focus == s.get_by_role(Role::Link, "2b"));
  // Escape closes it and gives the focus back to the trigger.
  s.key(Key::Escape);
  EXPECT(!nm_open(two));
  EXPECT(s.doc.focus == two);
  EXPECT(!s.query_by_role(Role::Link, "2b"));
  s.advance(600);
  EXPECT(!nm_slot(nav, "navigation-menu-viewport"));
}

// viewport_align Trigger: the viewport centers under the open trigger (kept inside the list's
// start), and moves when another item opens.
TEST(ui_nav_navigation_menu_viewport_follows_the_trigger) {
  Screen s;
  nav_errors(s);
  s.mount(NmApp, NmAppProps{.viewport = true, .align_trigger = true});
  Element* nav = s.get_by_role(Role::Navigation, "Main");
  Element* list = s.within(nav).get_by_role(Role::List);
  REQUIRE(nav && list);
  auto expect_under = [&](Str name, Str link) {
    Element* trigger = s.get_by_role(Role::Button, name);
    Element* viewport = nm_slot(nav, "navigation-menu-viewport");
    Element* content = nm_content(s.get_by_role(Role::Link, link));
    REQUIRE(trigger && viewport && content);
    Rect tb = s.box(trigger), lb = s.box(list), vb = s.box(viewport);
    f32 want = (tb.x0 + tb.x1) * 0.5f - vb.w() * 0.5f;
    want = max(lb.x0, min(want, lb.x1 - vb.w()));
    EXPECT_NEAR(vb.x0, want, 0.5);
    EXPECT_NEAR(s.box(content).x0, vb.x0 + 1, 0.5);
  };
  s.click(s.get_by_role(Role::Button, "Two"));
  expect_under("Two", "2a");
  Element* viewport = nm_slot(nav, "navigation-menu-viewport");
  f32 x2 = s.box(viewport).x0;
  EXPECT(x2 > s.box(list).x0 + 1);
  s.hover(s.get_by_role(Role::Button, "Three"));
  expect_under("Three", "3a");
  EXPECT(nm_slot(nav, "navigation-menu-viewport") == viewport);
  EXPECT(s.box(viewport).x0 > x2 + 1);
  s.hover(s.get_by_role(Role::Button, "One"));
  expect_under("One", "1a");
}

// The indicator and the viewport follow geometry the menu does not render: a trigger before the
// open one widening, the open content gaining a row.
TEST(ui_nav_navigation_menu_geometry_follows_resizes) {
  Screen s;
  nav_errors(s);
  s.mount(NmApp, NmAppProps{.viewport = true, .indicator = true});
  Element* nav = s.get_by_role(Role::Navigation, "Main");
  Element* two = s.get_by_role(Role::Button, "Two");
  REQUIRE(nav && two);
  s.click(two);
  Element* indicator = nm_slot(nav, "navigation-menu-indicator");
  Element* viewport = nm_slot(nav, "navigation-menu-viewport");
  Element* c2 = nm_content(s.get_by_role(Role::Link, "2a"));
  REQUIRE(indicator && viewport && c2);
  f32 x = s.box(two).x0;
  EXPECT_NEAR(s.box(indicator).x0, x, 0.5);
  g_nm_wide.set(true);
  s.act();
  REQUIRE(s.box(two).x0 > x + 20);
  EXPECT_NEAR(s.box(indicator).x0, s.box(two).x0, 0.5);
  EXPECT_NEAR(s.box(indicator).w(), s.box(two).w(), 0.5);
  f32 h = viewport->rect.h();
  g_nm_rows.set(true);
  s.act();
  REQUIRE(c2->rect.h() > h + 10);
  EXPECT_NEAR(viewport->rect.h(), c2->rect.h(), 0.01);
  EXPECT_NEAR(viewport->rect.w(), c2->rect.w(), 0.01);
}

// Leaving one trigger before its delayed open and resting on the next: the first one's pending
// close must not cancel the second one's delayed open.
TEST(ui_nav_navigation_menu_close_timer_keeps_the_next_delayed_open) {
  Screen s;
  nav_errors(s);
  s.mount(NmApp, NmAppProps{});
  Element* one = s.get_by_role(Role::Button, "One");
  Element* two = s.get_by_role(Role::Button, "Two");
  REQUIRE(one && two);
  s.hover(one);
  s.advance(100);
  EXPECT(!nm_open(one));
  s.hover(two);
  s.advance(100);
  EXPECT(!nm_open(two));
  s.advance(150);
  EXPECT(nm_open(two));
  EXPECT(!nm_open(one));
}

TEST(ui_nav_breadcrumb_separator_vertically_centered) {
  Screen s;
  nav_errors(s);
  s.mount(+[]() {
    return Breadcrumb({},
        BreadcrumbList({},
                       BreadcrumbItem({}, el(Tag::A, kBreadcrumbLink, "Home")->attr("href", "/")),
                       BreadcrumbSeparator({}),
                       BreadcrumbItem({}, BreadcrumbPage({}, "Current"))));
  });
  Element* home = s.get_by_role(Role::Link, "Home");
  Element* sep = nullptr;
  for (Element* el = home->parent->next; el; el = el->next)
    if (attr_of(el, "data-slot") == Str("breadcrumb-separator")) {
      sep = el;
      break;
    }
  REQUIRE(home && sep && sep->first);
  Rect hb = s.box(home), sb = s.box(sep->first);
  EXPECT_NEAR((hb.y0 + hb.y1) * 0.5f, (sb.y0 + sb.y1) * 0.5f, 1.5f);
}

TEST(ui_nav_navigation_menu_paints_above_following_sibling) {
  Screen s({.viewport = {420, 260}, .pixels = true});
  nav_errors(s);
  s.mount(+[]() {
    return div(
        "flex flex-col gap-2 p-4 bg-background",
        NavigationMenu({.viewport = true},
            NavigationMenuList({},
                NavigationMenuItem({.value = "one"}, NavigationMenuTrigger({}, "Open"),
                    NavigationMenuContent({},
                        div("w-[220px] h-[120px] bg-primary text-primary-foreground p-2", "Panel"))))),
        div("relative z-10 w-[260px] h-[140px] bg-destructive text-destructive-foreground", "Following")->test_id("below"));
  });
  s.click(s.get_by_role(Role::Button, "Open"));
  Element* panel = s.get_by_text("Panel");
  Element* below = s.get_by_test_id("below");
  REQUIRE(panel && below);
  Rect pb = s.box(panel), bb = s.box(below);
  // Find an overlap point between the open panel and the following z-10 sibling.
  i32 px = (i32)((max(pb.x0, bb.x0) + min(pb.x1, bb.x1)) * 0.5f);
  i32 py = (i32)((max(pb.y0, bb.y0) + min(pb.y1, bb.y1)) * 0.5f);
  REQUIRE(px > (i32)pb.x0 && py > (i32)pb.y0);
  Color painted = s.pixel(px, py);
  Color expected = panel->style->background;
  EXPECT_EQ(painted.r, expected.r);
  EXPECT_EQ(painted.g, expected.g);
  EXPECT_EQ(painted.b, expected.b);
}

// The content closing stays mounted while it animates out: nothing in it takes the focus or a
// press, and assistive technology no longer sees it.
TEST(ui_nav_navigation_menu_closing_content_is_inert) {
  Screen s({.animate = true});
  nav_errors(s);
  s.mount(NmApp, NmAppProps{});
  Element* one = s.get_by_role(Role::Button, "One");
  Element* two = s.get_by_role(Role::Button, "Two");
  REQUIRE(one && two);
  s.focus(one);
  s.key(Key::Enter);
  s.advance(400);
  s.key(Key::Down);
  EXPECT(s.doc.focus == s.get_by_role(Role::Link, "1a"));
  s.key(Key::Escape);
  EXPECT(!nm_open(one));
  EXPECT(s.doc.focus == one);
  Element* closing = nm_content(s.query_by_text("1a"));
  REQUIRE(closing);
  EXPECT_EQ(attr_of(closing, "data-state"), "closed");
  EXPECT(find_attr(closing, "inert"));
  EXPECT_EQ(attr_of(closing, "aria-hidden"), "true");
  EXPECT(!s.query_by_role(Role::Link, "1a"));
  s.tab();
  EXPECT(s.doc.focus == two);
  s.tab(true);
  EXPECT(s.doc.focus == one);
  g_nm_selects = 0;
  Rect b = s.box(s.query_by_text("1b"));
  s.click_at({(b.x0 + b.x1) * 0.5f, (b.y0 + b.y1) * 0.5f});
  EXPECT_EQ(g_nm_selects, 0u);
  s.advance(600);
  EXPECT(!s.query_by_text("1a"));
}

// Callbacks that release the menu or move the focus while it closes.
static StateHandle<bool> g_nm_mounted;
static u32 g_nm_unmount = 0;  // 1: on_select unmounts the menu, 2: on_value_change does, 3: on opening
static String g_nm_seen;
static bool g_nm_steal_focus = false;
static Screen* g_nm_screen = nullptr;

static void nm_steal_focus() {
  if (g_nm_steal_focus) focus(&g_nm_screen->doc, g_nm_screen->get_by_role(Role::Button, "Outside"), true);
}

Node* NmCallbackApp() {
  g_nm_mounted = use_state(true);
  Node* menu = !g_nm_mounted.get()
                   ? nullptr
                   : NavigationMenu({.on_value_change =
                              [](Str v) {
                                if (!v.len() && g_nm_unmount == 2) g_nm_mounted.set(false);
                                if (!v.len()) nm_steal_focus();
                                if (v.len() && g_nm_unmount == 3) {
                                  g_nm_mounted.set(false);
                                  g_nm_screen->act();
                                  g_nm_seen = String(v);  // still the value after the unmount
                                }
                              },
                          .label = "Site"},
                         NavigationMenuList({},
                             NavigationMenuItem({.value = "one"}, NavigationMenuTrigger({}, "One"),
                                 NavigationMenuContent({},
                                     el(Tag::Ul, "grid w-[200px]",
                                           el(Tag::Li, "",
                                                 NavigationMenuLink({.href = "#",
                                                                     .on_select =
                                                                         [](Event&) {
                                                                           if (g_nm_unmount == 1) g_nm_mounted.set(false);
                                                                         }},
                                                                    "1a"))))),
                             NavigationMenuItem({}, NavigationMenuTrigger({}, "Two"),
                                                NavigationMenuContent({},
                                                                      el(Tag::Ul, "grid w-[200px]",
                                                                            el(Tag::Li, "", NavigationMenuLink({.href = "#"}, "2a")))))));
  return div("flex flex-col items-start p-4", menu, el(Tag::Button, "mt-[300px]", "Outside"));
}

TEST(ui_nav_navigation_menu_callbacks_release_the_menu) {
  Screen s;
  nav_errors(s);
  g_nm_screen = &s;
  s.mount(NmCallbackApp);
  REQUIRE(s.get_by_role(Role::Navigation, "Site"));
  // on_select unmounts the menu while its link closes it.
  g_nm_unmount = 1;
  s.click(s.get_by_role(Role::Button, "One"));
  s.focus(s.get_by_role(Role::Link, "1a"));
  s.key(Key::Enter);
  EXPECT(!s.query_by_role(Role::Navigation, "Site"));
  EXPECT_EQ(overlay::overlay_stats(&s.doc).layers, 0u);
  s.advance(500);
  // on_value_change unmounts it while Escape closes it.
  g_nm_unmount = 2;
  g_nm_mounted.set(true);
  s.act();
  s.focus(s.get_by_role(Role::Button, "One"));
  s.key(Key::Enter);
  s.key(Key::Down);
  EXPECT(s.doc.focus == s.get_by_role(Role::Link, "1a"));
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::Navigation, "Site"));
  EXPECT_EQ(overlay::overlay_stats(&s.doc).layers, 0u);
  s.advance(500);
  // on_value_change moving the focus elsewhere keeps it there (the trigger does not take it back).
  g_nm_unmount = 0;
  g_nm_steal_focus = true;
  g_nm_mounted.set(true);
  s.act();
  s.focus(s.get_by_role(Role::Button, "One"));
  s.key(Key::Enter);
  s.key(Key::Down);
  s.key(Key::Enter);
  EXPECT(!nm_open(s.get_by_role(Role::Button, "One")));
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Outside"));
  g_nm_steal_focus = false;
  g_nm_screen = nullptr;
  EXPECT_EQ(s.errors, 0u);
}

// on_value_change unmounting the menu while the pointer switches to an unnamed item: the value
// it got (the item's generated id) stays readable, and the trigger's handler touches nothing the
// unmount released.
TEST(ui_nav_navigation_menu_value_change_unmounts_during_a_switch) {
  Screen s;
  nav_errors(s);
  g_nm_screen = &s;
  g_nm_unmount = 0;
  g_nm_seen = String();
  s.mount(NmCallbackApp);
  Element* one = s.get_by_role(Role::Button, "One");
  Element* two = s.get_by_role(Role::Button, "Two");
  REQUIRE(one && two);
  String id(attr_of(two, "id"));
  REQUIRE(id.len() > 0);
  s.click(one);
  EXPECT(nm_open(one));
  g_nm_unmount = 3;
  s.hover(two);
  EXPECT_EQ(g_nm_seen.str(), id.str());
  EXPECT(!s.query_by_role(Role::Navigation, "Site"));
  EXPECT_EQ(overlay::overlay_stats(&s.doc).layers, 0u);
  s.advance(500);
  // Mounted again, it works.
  g_nm_unmount = 0;
  g_nm_mounted.set(true);
  s.act();
  s.hover(s.get_by_role(Role::Button, "Two"));
  s.advance(250);
  EXPECT(nm_open(s.get_by_role(Role::Button, "Two")));
  g_nm_screen = nullptr;
  EXPECT_EQ(s.errors, 0u);
}

// Router links in a menu: active while their page shows; selecting one navigates and closes it.
Node* NmRouterShell() {
  return div("flex flex-col gap-4",
                NavigationMenu({.viewport = false},
                               NavigationMenuList({},
                                                  NavigationMenuItem({}, NavigationMenuTrigger({}, "Pages"),
                                                                     NavigationMenuContent({},
                                                                                           el(Tag::Ul, "grid w-[200px]",
                                                                                                 el(Tag::Li, "", NavigationMenuLink({.to = "/a"}, "Page A")),
                                                                                                 el(Tag::Li, "", NavigationMenuLink({.to = "b"}, "Page B"))))))),
                Outlet());
}
namespace nm {
inline constexpr Route Root = {.path = "/", .component = NmRouterShell};
inline constexpr Route A = {.parent = &Root, .path = "a", .component = CrumbPage, .title = "A"};
inline constexpr Route B = {.parent = &Root, .path = "b", .component = CrumbPage, .title = "B"};
inline constexpr const Route* kTable[] = {&Root, &A, &B};
}  // namespace nm

TEST(ui_nav_navigation_menu_router_links) {
  Router router(nm::kTable);
  Screen s;
  nav_errors(s);
  s.mount(NavApp, NavAppProps{&router});
  Element* pages = s.get_by_role(Role::Button, "Pages");
  REQUIRE(pages);
  s.click(pages);
  Element* a = s.get_by_role(Role::Link, "Page A");
  REQUIRE(a);
  EXPECT_EQ(attr_of(a, "href"), "/a");
  EXPECT_EQ(attr_of(s.get_by_role(Role::Link, "Page B"), "href"), "/b");
  EXPECT_EQ(attr_of(a, "data-active"), "false");
  s.click(a);
  EXPECT_EQ(router.location().path, "/a");
  EXPECT(!nm_open(pages));
  EXPECT(s.doc.focus == pages);
  s.advance(400);
  s.click(pages);
  EXPECT_EQ(attr_of(s.get_by_role(Role::Link, "Page A"), "data-active"), "true");
  EXPECT_EQ(attr_of(s.get_by_role(Role::Link, "Page A"), "aria-current"), "page");
  EXPECT_EQ(attr_of(s.get_by_role(Role::Link, "Page B"), "data-active"), "false");
  s.focus(s.get_by_role(Role::Link, "Page B"));
  s.key(Key::Enter);
  EXPECT_EQ(router.location().path, "/b");
  EXPECT(!nm_open(pages));
}

TEST(ui_nav_gallery_navigation_menu_page) {
  Router router(gallery::routes::kTable, {.initial = "/navigation-menu"});
  g_nav_gallery_router = &router;
  Screen s({.viewport = {1280, 820}});
  nav_errors(s);
  s.mount(NavGallery);
  Array<Element*> menus = s.get_all_by_role(Role::Navigation, "Main");
  REQUIRE_EQ(menus.len, 3);
  // the registry's demo: Home opens its hero link and entries; Components its six entries.
  s.click(s.within(menus[0]).get_by_role(Role::Button, "Home"));
  EXPECT(s.within(menus[0]).query_by_role(Role::Link, "inkwell ui", Match::Substring));
  s.hover(s.within(menus[0]).get_by_role(Role::Button, "Components"));
  Element* content = nm_content(s.within(menus[0]).get_by_text("Tooltip"));
  REQUIRE(content);
  EXPECT_EQ(s.within(content).get_all_by_role(Role::Link).len, 6);
  s.key(Key::Escape);
  // The viewport demo.
  s.click(s.within(menus[1]).get_by_role(Role::Button, "Home"));
  EXPECT(s.within(menus[1]).query_by_text("Introduction"));
  s.key(Key::Escape);
  // Router links: this page's link is active; another one navigates.
  s.click(s.within(menus[2]).get_by_role(Role::Button, "Navigation"));
  EXPECT_EQ(attr_of(s.within(menus[2]).get_by_role(Role::Link, "Navigation Menu", Match::Substring), "data-active"), "true");
  s.click(s.within(menus[2]).get_by_role(Role::Link, "Breadcrumb", Match::Substring));
  EXPECT_EQ(router.location().path, "/breadcrumb");
  g_nav_gallery_router = nullptr;
}
}  // namespace iw::ui::test_nav
