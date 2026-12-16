#pragma once
// Pagination (inkwell ui pagination.tsx): a nav (role navigation, aria-label "pagination") around a
// list of page links styled as buttons (PaginationLink: ghost, outline for the current page with
// aria-current="page" and data-active), Previous and Next links with their chevrons, and
// PaginationEllipsis for skipped pages. The links are anchors (focusable, Enter activates them) that
// call on_click: the app keeps the page in state, or navigates (a Navigator call) for pages that are
// routes. Paginator lays out the usual set for a page and a page count (the first and last pages,
// the current one with its siblings, ellipses between), with Previous and Next disabled at the ends.
//
//   Pagination({},
//              PaginationContent({},
//                                PaginationItem({}, PaginationPrevious({.on_click = prev})),
//                                PaginationItem({}, PaginationLink({.active = true}, "1")),
//                                PaginationItem({}, PaginationNext({.on_click = next}))));
//   Paginator({.page = page.get(), .count = 10, .on_change = [page](u32 n) { page.set(n); }});
#include "ui/components/button.h"
#include "ui/icons.h"

namespace iw::ui::components {

constexpr Str kPagination = "mx-auto flex w-full justify-center";
constexpr Str kPaginationContent = "flex flex-row items-center gap-1";
constexpr Str kPaginationPrevious = "gap-1 px-2.5 sm:ps-2.5";
constexpr Str kPaginationNext = "gap-1 px-2.5 sm:pe-2.5";
constexpr Str kPaginationEllipsis = "flex size-8 items-center justify-center";

struct PaginationLinkProps {
  bool active = false;                  // isActive: the current page
  ButtonSize size = ButtonSize::Icon;   // Previous and Next: Default
  bool disabled = false;                // no pointer events, no focus, aria-disabled (the first page's Previous)
  Str href;                             // the anchor's href (empty: "#", like the registry's examples)
  Fn<void()> on_click;
  Str classes;
};

struct PaginationPartProps {
  Str classes;
};

template<typename... C> Node* Pagination(const PaginationPartProps& p, C&&... children) {
  return el(Tag::Nav, detail::merge(kPagination, p.classes), forward<C>(children)...)
      ->role("navigation")
      ->aria("label", "pagination")
      ->data("slot", "pagination");
}
template<typename... C> Node* PaginationContent(const PaginationPartProps& p, C&&... children) {
  return el(Tag::Ul, detail::merge(kPaginationContent, p.classes), forward<C>(children)...)
      ->data("slot", "pagination-content");
}
template<typename... C> Node* PaginationItem(const PaginationPartProps& p, C&&... children) {
  return el(Tag::Li, p.classes, forward<C>(children)...)->data("slot", "pagination-item");
}

// A page link: the children are its label.
template<typename... C> Node* PaginationLink(const PaginationLinkProps& p, C&&... children) {
  Str cls = detail::merge(button_classes(p.active ? ButtonVariant::Outline : ButtonVariant::Ghost, p.size), p.classes);
  Node* a = el(Tag::A, cls, forward<C>(children)...)
                ->attr("href", p.href.len() ? p.href : Str("#"))
                ->data("slot", "pagination-link")
                ->data("active", p.active ? Str("true") : Str("false"));
  if (p.active) a->aria("current", "page");
  if (p.disabled) return a->disabled()->aria("disabled", "true");
  if (p.on_click) a->on_click(p.on_click);
  return a;
}

inline Node* PaginationPrevious(const PaginationLinkProps& p) {
  PaginationLinkProps q = p;
  q.size = ButtonSize::Default;
  q.classes = detail::merge(kPaginationPrevious, p.classes);
  return PaginationLink(q, icon("rtl:rotate-180", icons::ChevronLeft), el(Tag::Span, "hidden sm:block", "Previous"))
      ->aria("label", "Go to previous page");
}

inline Node* PaginationNext(const PaginationLinkProps& p) {
  PaginationLinkProps q = p;
  q.size = ButtonSize::Default;
  q.classes = detail::merge(kPaginationNext, p.classes);
  return PaginationLink(q, el(Tag::Span, "hidden sm:block", "Next"), icon("rtl:rotate-180", icons::ChevronRight))
      ->aria("label", "Go to next page");
}

// Skipped pages: hidden from assistive technology.
inline Node* PaginationEllipsis(const PaginationPartProps& p = {}) {
  return el(Tag::Span, detail::merge(kPaginationEllipsis, p.classes), icon("size-4", icons::MoreHorizontal),
               el(Tag::Span, "sr-only", "More pages"))
      ->aria("hidden", "true")
      ->data("slot", "pagination-ellipsis");
}

// The pages a paginator shows for `page` of `count` (from 1): the first and the last, the current
// one with `siblings` pages on each side, 0 for an ellipsis where pages are skipped. The number of
// entries stays the same while the page moves (2 x siblings + 5 once there are more pages than
// that). Returns how many were written (at most cap). The arithmetic is 64-bit (no wrap at the
// end of the u32 range) and the runs stop at cap.
inline u32 pagination_range(u32 page, u32 count, u32 siblings, u32* out, u32 cap) {
  u32 n = 0;
  auto put = [&](u64 v) {
    if (n < cap) out[n++] = (u32)v;
  };
  auto run = [&](u64 from, u64 to) {
    for (u64 i = from; i <= to && n < cap; i++) put(i);
  };
  if (!count || !cap) return 0;
  u64 c = count, s = siblings, at = clamp(page, 1u, count);
  u64 slots = 2 * s + 5;  // first, ellipsis, siblings around the page, ellipsis, last
  if (c <= slots) {
    run(1, c);
    return n;
  }
  u64 left = at > s + 1 ? at - s : 1;
  u64 right = min(at + s, c);
  bool left_dots = left > 3, right_dots = right + 2 < c;
  if (!left_dots) {
    run(1, 2 * s + 3);
    put(0);
    put(c);
  } else if (!right_dots) {
    put(1);
    put(0);
    run(c - (2 * s + 2), c);
  } else {
    put(1);
    put(0);
    run(left, right);
    put(0);
    put(c);
  }
  return n;
}

struct PaginatorProps {
  u32 page = 1;      // the current page, from 1
  u32 count = 1;     // pages
  u32 siblings = 1;  // pages shown on each side of the current one
  Fn<void(u32 page)> on_change;
  Str classes;       // of the nav
};

namespace detail {
// What a link of a paginator does (the callback and its page fit in a link's click). A page link
// also records its page for the focus: the links keep their places when the page changes (they are
// relabeled, nothing is created), so after the render the focus moves to the link showing it.
struct PageClick {
  Ref<Fn<void(u32)>> change;
  Ref<u32> follow;
  u32 page;
  u32 follows;  // a page link (Previous and Next keep the focus)
  void operator()() const {
    if (follows) follow.set(page);
    // A copy: the callback may unmount the paginator, which releases the ref's storage.
    Fn<void(u32)>* f = change.ptr();
    if (!f || !*f) return;
    Fn<void(u32)> call = *f;
    call(page);
  }
};

inline Node* PaginatorView(const PaginatorProps& p) {
  constexpr u32 kCap = 64;
  u32 pages[kCap];
  u32 n = pagination_range(p.page, p.count, min(p.siblings, (kCap - 5) / 2), pages, kCap);
  u32 page = clamp(p.page, 1u, max(p.count, 1u));
  Ref<Element*> nav = use_ref<Element*>(nullptr);
  Ref<u32> follow = use_ref(0u);
  Ui* uip = &current_ui();
  // The focus inside the paginator moves to the current page's link when a page link activated
  // the page, or when Previous or Next had it and became disabled (the first or the last page).
  use_layout_effect(
      [uip, nav, follow, page] {
        bool activated = follow.get() == page;
        follow.set(0);
        Element* root = nav.get();
        Element* focus = uip->document()->focus;
        if (!root || !root->first || !focus || !(activated || (focus->state & StateDisabled))) return;
        Element* up = focus;
        while (up && up != root) up = up->parent;
        if (!up) return;
        for (Element* li = root->first->first; li; li = li->next) {
          if (li->first && find_attr(li->first, "aria-current")) {
            if (li->first != focus) uip->focus(li->first);
            return;
          }
        }
      },
      page);
  Ref<Fn<void(u32)>> change = use_ref<Fn<void(u32)>>(nullptr);  // the links' clicks share the callback
  change.set(p.on_change);
  Node** kids = alloc<Node*>(n + 2);
  u32 k = 0;
  kids[k++] = PaginationItem(
      {}, PaginationPrevious({.disabled = page <= 1, .on_click = PageClick{change, follow, page - 1, 0}}));
  for (u32 i = 0; i < n; i++) {
    u32 v = pages[i];
    kids[k++] = PaginationItem(
        {}, v ? PaginationLink({.active = v == page, .on_click = PageClick{change, follow, v, 1}}, fmt("%u", v))
              : PaginationEllipsis());
  }
  kids[k++] = PaginationItem(
      {}, PaginationNext({.disabled = page >= p.count, .on_click = PageClick{change, follow, page + 1, 0}}));
  return Pagination({.classes = p.classes}, PaginationContent({}, Slice<Node*>(kids, k)))->ref(nav);
}
}  // namespace detail

// Previous, the pages of pagination_range and Next, for a page in state. A page change relabels the
// links in place (no allocation while the ellipses stay where they are). The focus follows the page
// a page link activated, and leaves Previous or Next for the current page when they become disabled.
inline Node* Paginator(const PaginatorProps& p) { return component(detail::PaginatorView, p); }

}  // namespace iw::ui::components
