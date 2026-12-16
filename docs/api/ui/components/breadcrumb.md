# `ui/components/breadcrumb.h`

A breadcrumb trail shows where a page sits in your app: the pages above it,
in a row, from the top down, as in Home > Shelves > West. Each step but the
last is a link back to its page, and the last one is the page the person is
on. From a page three steps down, one click on the trail goes back up.

The trail is made of parts, and each part has a function that builds it.
`Breadcrumb` is the outside, `BreadcrumbList` is the row, and each
`BreadcrumbItem` in the row holds one step: a `BreadcrumbLink`, or the
`BreadcrumbPage` at the end. A `BreadcrumbSeparator` goes between two items.
If your app shows its pages with the router, `RouteBreadcrumb`, at the end of
this page, builds the whole trail for you from the titles of your routes.

Call each part yourself. It returns its node, and takes a
`BreadcrumbPartProps` struct (`{}` or `{.classes = "..."}`) first, then what
goes inside, in order:
`BreadcrumbItem({}, BreadcrumbPage({}, "West"))` is an item that
holds the page West. The `...` in a declaration means that a part takes as
many children as you give it.

```cpp
struct BreadcrumbPartProps {
  Str classes;
};
```

Props shared by `Breadcrumb`, `BreadcrumbList`, `BreadcrumbItem`,
`BreadcrumbSeparator`, `BreadcrumbPage`, and `BreadcrumbEllipsis`. Its single
`classes` field (default empty) appends utility classes after the part's own
classes so yours win on conflict. Pass `{}` for defaults or
`{.classes = "mb-4"}` to add spacing or styling.

```cpp
template<typename... C> Node* Breadcrumb(const BreadcrumbPartProps& p, C&&... children);
```

Builds the outside of a trail and returns its node: a `Tag::Nav` element
around one `BreadcrumbList`. A screen reader knows it as navigation, with the
name breadcrumb. It adds no space and no color, and your classes are the only
ones it has: `"mb-4"` leaves 16 px under the trail.

```cpp
template<typename... C> Node* BreadcrumbList(const BreadcrumbPartProps& p, C&&... children);
```

Builds the row of a trail and returns its node: an ordered list, `Tag::Ol`,
with its items side by side and centered on one line. Its words are 14 px, in
the muted color, which is softer than normal text. There are 6 px between
two children, or 10 px in a window at least 640 px wide. A trail too long for
its row goes on in a second row, instead of running past the edge.

```cpp
template<typename... C> Node* BreadcrumbItem(const BreadcrumbPartProps& p, C&&... children);
```

Builds one step of the trail and returns its node: a list item, `Tag::Li`,
around a link or the page. What an item holds sits in a row, centered, with
6 px between two children.

```cpp
template<typename... C> Node* BreadcrumbLink(const LinkProps& p, C&&... children);
```

Builds a link to a page of the trail and returns its node. Its props are
`LinkProps`, the props of every router link, which the
[router page](../router.md) explains. `.to` is the path to go to, as in
`BreadcrumbLink({.to = "/shelves", .end = true}, "Shelves")`. A click on
it shows that page, and so does Enter while it has the keyboard focus. Its
words have the muted color of the row, and turn to the color of normal text
while the pointer is over them.

Give each link `.end = true`. Without it, a link counts as the current page
whenever its path is the start of the path that shows: a link to `/shelves`
counts while `/shelves/west` shows. It then gets `aria-current="page"`, the
mark that tells a screen reader which page is the current one, so the trail
would have two of them, Shelves and West.

The link works only inside a `RouterProvider`, the component that shows the
pages of your app, as
[Two pages and links between them](../../../guide/recipes.md#two-pages-and-links-between-them)
sets up. Outside one, it shows its words, but a click on it goes nowhere.

```cpp
template<typename... C> Node* BreadcrumbSeparator(const BreadcrumbPartProps& p, C&&... children);
```

Builds a separator out of what you give it, and returns its node.
`BreadcrumbSeparator({}, "/")` is a slash. The first argument
is a `BreadcrumbPartProps` struct, and an icon you give it, like
`icon("", icons::Slash)`, is made 14 px. A separator is a list item of its
own, between two `BreadcrumbItem`s, and a screen reader skips it.

```cpp
inline Node* BreadcrumbSeparator(const BreadcrumbPartProps& p = {});
```

Builds the usual separator, a chevron, and returns its node: an arrow head
14 px tall that points to the next step. Under an element with
`->attr("dir", "rtl")`, for a language written from right to left like
Arabic, it points to the left, the way the trail then reads. The optional
argument is a `BreadcrumbPartProps` defaulting to `{}`:
`BreadcrumbSeparator()`.

```cpp
template<typename... C> Node* BreadcrumbPage(const BreadcrumbPartProps& p, C&&... children);
```

Builds the last step, the page the person is on, and returns its node. It is
in the color of normal text, so it stands out from the softer links before
it. It is not a link: a click on it does nothing, and Tab passes it by. A
screen reader knows it as the current page, a link that is turned off.

```cpp
inline Node* BreadcrumbEllipsis(const BreadcrumbPartProps& p = {});
```

Builds three dots that stand for the steps a long trail leaves out, as in
Home > ... > West, and returns its node. The dots are 16 px wide, in a square
36 px wide and tall, so a row with them is 36 px tall instead of 20 px. A
screen reader skips them. The optional argument is a
`BreadcrumbPartProps` defaulting to `{}`.

Example (`trail.inc`):

```cpp
#include "ui/components/breadcrumb.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

// Mount under a RouterProvider, so that a click on the link goes to /shelves.
Node* example() {
  return Breadcrumb({},
      BreadcrumbList({},
          BreadcrumbItem({}, BreadcrumbLink({.to = "/shelves", .end = true}, "Shelves")),
          BreadcrumbSeparator(),
          BreadcrumbItem({}, BreadcrumbEllipsis()),
          BreadcrumbSeparator({}, "/"),
          BreadcrumbItem({}, BreadcrumbPage({}, "West"))));
}
```

A trail built by hand, with one of each part. Shelves is a link to
`/shelves`, the dots stand for the steps between it and West, and West is the
page that shows. The trail uses both kinds of separator, the chevron and the
slash, only to show both: a real trail uses one kind all the way.

The comment at the top says to mount the example under a `RouterProvider`.
The picture is drawn with no router around it, so there a click on Shelves
would go nowhere.

```cpp
struct RouteBreadcrumbProps {
  const Route* home = nullptr;
  Str classes;
  bool operator==(const RouteBreadcrumbProps&) const = default;
};
```

The props of `RouteBreadcrumb`. Name only the fields you change, as in
`{.classes = "mb-4"}`:

| Field | What it does | Default |
|---|---|---|
| `home` | A route to put first, as a link, when the trail does not have it already. Use it when your pages are not inside the route of your home page: with `{.home = &kStart}`, the trail of `/shelves/west` starts with Start even when `/shelves` is not a child of it. The route needs a `title`, and no `:params` in its path | none |
| `classes` | Your classes for the outside of the trail, the `Breadcrumb`: `"mb-4"` leaves 16 px under it | none |

```cpp
inline Node* RouteBreadcrumb(const RouteBreadcrumbProps& p = {});
```

Builds the whole trail of the page that shows, from your routes, and returns
its node. For each route that matches the path, from the top down, it adds a
step named by the route's `title`: a link to that route's part of the path,
each with `.end = true`, and for the last one the page. A route with no
title adds no step. With the routes of the example below, the path
`/shelves/west` gives Home > Shelves > West, and the path `/shelves` gives
Home > Shelves, because the route that shows the page at `/shelves` itself
has no title. When the person goes to another page, the trail changes with
it. A trail has at most 32 steps.

`RouteBreadcrumb` reads the routes from the `RouterProvider` around it, so
it works only inside one. It shows the same trail wherever it is: in the
layout around every page, as below, or in one page.

Example (`route_trail.inc`):

```cpp
#include "ui/components/breadcrumb.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

// The layout around every page: the trail, then the page under it.
Node* Shell() {
  return div("", RouteBreadcrumb({.classes = "mb-4"}), Outlet());
}

Node* ShelfList() {
  return txt("text-sm", "Pick a shelf.");
}

Node* WestShelf() {
  return txt("text-sm", "Twelve books on this shelf.");
}

constexpr Route kHome{.path = "/", .component = Shell, .title = "Home"};
constexpr Route kShelves{.parent = &kHome, .path = "shelves", .title = "Shelves"};
constexpr Route kShelfList{.parent = &kShelves, .index = true, .component = ShelfList};
constexpr Route kWest{.parent = &kShelves, .path = "west", .component = WestShelf, .title = "West"};
constexpr const Route* kRoutes[] = {&kHome, &kShelves, &kShelfList, &kWest};

// The app makes the router once and shows this component with it:
//   Router router(kRoutes, {.initial = "/shelves/west"});
auto example(Router* router) {
  return RouterProvider(router);
}
```

A whole small app with a trail. `Shell` is the layout around every page: a
plain box, which `div` builds, holding `RouteBreadcrumb` at the top and
under it `Outlet()`, the place where the page of the current path shows.
`ShelfList` and `WestShelf` are the two pages. Each one is a line of words
that `txt` builds, with its classes first: Pick a shelf. and Twelve books
on this shelf. The four `Route` constants are the table of pages, each parent
before its children: Home at `/`, Shelves at `/shelves`, `ShelfList` at
`/shelves` itself, which `.index = true` marks, and West at `/shelves/west`,
which shows `WestShelf`. Shelves has no `component`, so in its place shows
the page of its child, and its `title` gives it a step in the trail.

As the comment says, the app makes a `Router` from the table once and shows
`example` with it. The router starts at `/shelves/west`, so the trail reads
Home > Shelves > West, above Twelve books on this shelf. A click on Shelves
goes to `/shelves`: the trail becomes Home > Shelves, and the page Pick a
shelf. This example has no picture. A picture is drawn from an `example`
that takes no arguments, and this one takes the router.
