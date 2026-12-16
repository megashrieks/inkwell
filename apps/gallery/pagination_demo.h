#pragma once
// Pagination (inkwell ui pagination-demo), with the page in state, and Paginator over a list: the
// pages around the current one, ellipses for the others, Previous and Next disabled at the ends.
#include "section.h"

namespace gallery {

// pagination-demo: pages 1 to 3, the current one outlined, more after the ellipsis.
inline Node* PaginationDemo() {
  StateHandle<u32> page = use_state(2u);
  u32 at = page.get();
  auto link = [&](u32 n) {
    return PaginationItem({},
                          PaginationLink({.active = at == n, .on_click = [page, n] { page.set(n); }}, fmt("%u", n)));
  };
  return Pagination({},
                    PaginationContent({},
                                      PaginationItem({}, PaginationPrevious({.on_click = [page] {
                                                                                   if (page.get() > 1) page.set(page.get() - 1);
                                                                                 }})),
                                      link(1), link(2), link(3), PaginationItem({}, PaginationEllipsis()),
                                      PaginationItem({}, PaginationNext({.on_click = [page] {
                                                                               if (page.get() < 3) page.set(page.get() + 1);
                                                                             }}))));
}

// A list of 48 releases, 6 per page.
inline Node* PaginatedListDemo() {
  constexpr u32 kItems = 48, kPerPage = 6, kPages = kItems / kPerPage;
  StateHandle<u32> page = use_state(1u);
  u32 first = (page.get() - 1) * kPerPage;
  return div(
      "flex w-full max-w-lg flex-col gap-4",
      div("flex flex-col rounded-md border",
             repeat(kPerPage,
                       [&](u32 i) {
                         u32 n = first + i;
                         return div("flex items-center gap-2 border-b px-4 py-2 text-sm last:border-b-0",
                                       icon("size-4 text-muted-foreground", icons::GitBranch),
                                       txt("", fmt("v2.%u.0", kItems - n)),
                                       txt("ms-auto text-xs text-muted-foreground", fmt("%u day%s ago", n + 1, n ? "s" : "")))
                             ->key(i);
                       }))
          ->test_id("paginated-list"),
      Paginator({.page = page.get(), .count = kPages, .on_change = [page](u32 n) { page.set(n); }}));
}

inline Node* PaginationSections() {
  return div("flex flex-col gap-12",
                section("Pagination", "Page links, the current page outlined, Previous and Next.", component(PaginationDemo)),
                section("Paginator", "The pages around the current one, ellipses for the others, the ends disabled.",
                        component(PaginatedListDemo)));
}

}  // namespace gallery
