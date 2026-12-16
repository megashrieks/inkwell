// Task 5: router with a list page, a detail page with a route parameter, and back navigation.
#include "ui/components/button.h"
#include "ui/router.h"
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;
using namespace iw::ui::testing;

static constexpr Str kBooks[] = {"Dunes", "Islands", "Rivers"};

struct BookParams {
  Str id;
};

static Node* AppShell();
static Node* BookList();
static Node* BookPage();

static constexpr Route shell = {.path = "/", .component = AppShell};
static constexpr Route list = {.parent = &shell, .index = true, .component = BookList};
static constexpr RouteOf<BookParams> book = route<BookParams>({.parent = &shell, .path = "books/:id", .component = BookPage});

static Node* AppShell() {
  return div("flex flex-col gap-4 p-4", el(Tag::H1, "text-xl", "Library"), Outlet());
}

static Node* BookList() {
  return el(Tag::Ul, "flex flex-col gap-2", repeat(3, [&](u32 i) {
    return el(Tag::Li, "", Link({.to = fmt("/books/%u", i)}, kBooks[i]))->key(i);
  }));
}

static Node* BookPage() {
  BookParams p = use_params(book);
  Navigator nav = use_navigate();
  u32 i = p.id.len() == 1 ? u32(p.id[0] - '0') : 99;
  return div("flex flex-col gap-2", el(Tag::H2, "", i < 3 ? kBooks[i] : Str("Unknown book")),
                Button({.variant = ButtonVariant::Outline, .on_click = [nav] { nav.back(); }}, "Back"));
}

static Node* Root(Router* const& router) { return RouterProvider(router, Outlet()); }

int main() {
  static constexpr const Route* routes[] = {&shell, &list, &book};
  Router router(routes);
  Screen sc;
  sc.mount(Root, &router);
  sc.click(sc.get_by_role(Role::Link, "Islands"));
  if (!sc.query_by_role(Role::Heading, "Islands")) { log_info("%s", sc.debug().c_str()); return 1; }
  sc.click(sc.get_by_role(Role::Button, "Back"));
  if (!sc.query_by_role(Role::Link, "Rivers")) { log_info("%s", sc.debug().c_str()); return 2; }
  log_info("task5 ok");
  return sc.errors != 0;
}
