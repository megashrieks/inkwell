#pragma once
// Breadcrumb (inkwell ui breadcrumb.tsx): the path to the current page, a nav (aria-label
// "breadcrumb") around an ordered list of items: links (BreadcrumbLink, router links that navigate
// on click and Enter), separators (BreadcrumbSeparator: a chevron, or what you give it; hidden from
// assistive technology) and the current page (BreadcrumbPage: aria-current="page"), with
// BreadcrumbEllipsis standing for collapsed items. RouteBreadcrumb builds the whole trail from the
// router's matched routes (use_matches): each level with a title links to its path, the last one is
// the page.
//
//   Breadcrumb({},
//              BreadcrumbList({},
//                             BreadcrumbItem({}, BreadcrumbLink({.to = "/"}, "Home")),
//                             BreadcrumbSeparator(),
//                             BreadcrumbItem({}, BreadcrumbPage({}, "Breadcrumb"))));
//   RouteBreadcrumb({.home = &routes::Home});
#include "ui/components/common.h"
#include "ui/icons.h"
#include "ui/router.h"

namespace iw::ui::components {

constexpr Str kBreadcrumbList = "flex flex-wrap items-center gap-1.5 text-sm break-words text-muted-foreground sm:gap-2.5";
constexpr Str kBreadcrumbItem = "inline-flex items-center gap-1.5";
constexpr Str kBreadcrumbLink = "transition-colors hover:text-foreground";
constexpr Str kBreadcrumbPage = "font-normal text-foreground";
constexpr Str kBreadcrumbSeparator = "inline-flex items-center [&>svg]:size-3.5";
constexpr Str kBreadcrumbEllipsis = "flex size-9 items-center justify-center";

struct BreadcrumbPartProps {
  Str classes;
};

// Each part takes extra classes (merged last) and its children.
template<typename... C> Node* Breadcrumb(const BreadcrumbPartProps& p, C&&... children) {
  return el(Tag::Nav, p.classes, forward<C>(children)...)->aria("label", "breadcrumb")->data("slot", "breadcrumb");
}
template<typename... C> Node* BreadcrumbList(const BreadcrumbPartProps& p, C&&... children) {
  return el(Tag::Ol, detail::merge(kBreadcrumbList, p.classes), forward<C>(children)...)->data("slot", "breadcrumb-list");
}
template<typename... C> Node* BreadcrumbItem(const BreadcrumbPartProps& p, C&&... children) {
  return el(Tag::Li, detail::merge(kBreadcrumbItem, p.classes), forward<C>(children)...)->data("slot", "breadcrumb-item");
}
// The current page: not a link (aria-disabled), aria-current="page".
template<typename... C> Node* BreadcrumbPage(const BreadcrumbPartProps& p, C&&... children) {
  return el(Tag::Span, detail::merge(kBreadcrumbPage, p.classes), forward<C>(children)...)
      ->data("slot", "breadcrumb-page")
      ->role("link")
      ->aria("disabled", "true")
      ->aria("current", "page");
}
// A separator with the given content (the registry's <BreadcrumbSeparator><SlashIcon /></BreadcrumbSeparator>).
template<typename... C>
  requires (sizeof...(C) > 0)
Node* BreadcrumbSeparator(const BreadcrumbPartProps& p, C&&... children) {
  return el(Tag::Li, detail::merge(kBreadcrumbSeparator, p.classes), forward<C>(children)...)
      ->data("slot", "breadcrumb-separator")
      ->role("presentation")
      ->aria("hidden", "true");
}
// The default separator: a chevron.
inline Node* BreadcrumbSeparator(const BreadcrumbPartProps& p = {}) {
  return BreadcrumbSeparator(p, icon("rtl:rotate-180", icons::ChevronRight));
}
// Collapsed items (often a dropdown menu's trigger).
inline Node* BreadcrumbEllipsis(const BreadcrumbPartProps& p = {}) {
  return el(Tag::Span, detail::merge(kBreadcrumbEllipsis, p.classes), icon("size-4", icons::MoreHorizontal),
               el(Tag::Span, "sr-only", "More"))
      ->data("slot", "breadcrumb-ellipsis")
      ->role("presentation")
      ->aria("hidden", "true");
}

namespace detail {
inline Node* BreadcrumbLinkView(const LinkProps& p) {
  return link_anchor(el(Tag::A, merge(kBreadcrumbLink, p.classes), children())->data("slot", "breadcrumb-link"),
                     use_link(p));
}
}  // namespace detail

// <BreadcrumbLink asChild><Link .../></BreadcrumbLink>: a router link (an anchor: focusable,
// navigates on click and Enter, data-active while its target shows).
template<typename... C> Node* BreadcrumbLink(const LinkProps& p, C&&... children) {
  return component(detail::BreadcrumbLinkView, p, forward<C>(children)...);
}

struct RouteBreadcrumbProps {
  // A first crumb linking to this route (its title, its path; a route without params), unless the
  // trail has it already: the app's home above routes that are not its children.
  const Route* home = nullptr;
  Str classes;  // of the nav
  bool operator==(const RouteBreadcrumbProps& o) const { return home == o.home && detail::same_view(classes, o.classes); }
};

namespace detail {
inline Node* RouteBreadcrumbView(const RouteBreadcrumbProps& p) {
  Slice<const RouteMatch* const> ms = use_matches();
  constexpr u32 kMax = 32;
  Str titles[kMax], paths[kMax];
  u32 n = 0;
  bool home = p.home && p.home->title.len();
  for (const RouteMatch* m : ms) home = home && m->route != p.home;
  if (home) {
    titles[n] = p.home->title;
    paths[n++] = href(*p.home);
  }
  for (const RouteMatch* m : ms) {
    if (!m->route->title.len() || n == kMax) continue;
    titles[n] = m->route->title;
    paths[n++] = m->pathname;
  }
  Node** kids = alloc<Node*>(n ? 2 * n - 1 : 1);
  u32 k = 0;
  // A link is keyed: the page above it becomes a link in the same row when the trail grows.
  for (u32 i = 0; i < n; i++) {
    if (i) kids[k++] = BreadcrumbSeparator();
    kids[k++] = BreadcrumbItem({}, i + 1 < n ? BreadcrumbLink({.to = paths[i], .end = true}, titles[i])->key(u64(1))
                                                 : BreadcrumbPage({}, titles[i]));
  }
  return Breadcrumb({.classes = p.classes}, BreadcrumbList({}, Slice<Node*>(kids, k)));
}
}  // namespace detail

// The trail of the location the calling component shows, from the routes' titles (Route::title):
// a link per level, the page last (levels without a title are skipped: pathless layouts).
inline Node* RouteBreadcrumb(const RouteBreadcrumbProps& p = {}) { return component(detail::RouteBreadcrumbView, p); }

}  // namespace iw::ui::components
