# `ui/components/pagination.h`

Page-navigation controls in two layers: the stateful `Paginator` helper for a 1-based page number and total count, and composable `Pagination` primitives (`PaginationContent`, `PaginationItem`, `PaginationLink`, `PaginationPrevious`, `PaginationNext`, `PaginationEllipsis`) plus the pure `pagination_range` slot calculator for custom layouts or routed URLs.

Links are focusable `<a>` anchors styled with button variants (`ButtonVariant::Outline` for the active page, `ButtonVariant::Ghost` otherwise, using `ButtonSize` from `ui/components/button.h`) and chevrons/dots from `ui/icons.h`. Call `Paginator` and all `Pagination*` builders directly without `component`. The examples below also use `use_state`, `u32`, and `Str`.

```cpp
struct PaginatorProps {
  u32 page = 1;
  u32 count = 1;
  u32 siblings = 1;
  Fn<void(u32 page)> on_change;
  Str classes;
};
```

Configuration for `Paginator`:

- `page`: current 1-based page number (`1` by default, clamped to `[1, max(count, 1)]`).
- `count`: total number of pages (`1` by default).
- `siblings`: number of neighboring page buttons rendered on each side of `page` (`1` by default; capped at `(64 - 5) / 2 = 29` internally).
- `on_change`: `Fn<void(u32 page)>` invoked with the target 1-based page number when any enabled page, Previous, or Next link is activated.
- `classes`: utility classes merged onto the outer `Pagination` `<nav>` landmark.

```cpp
inline Node* Paginator(const PaginatorProps& p);
```

High-level pagination control wrapping `component(detail::PaginatorView, p)` internally. Lays out `PaginationPrevious` (disabled at page `1`), the page numbers and ellipses computed by `pagination_range`, and `PaginationNext` (disabled at page `count`). Relabels existing links in place as the page moves and uses a layout effect to move focus to the new active page link after a page-button click or whenever focused Previous/Next becomes disabled at either end.

Example (`pages.inc`):

```cpp
#include "ui/components/pagination.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto page = use_state(5u);
  return Paginator({.page = page.get(), .count = 18, .on_change = [page](u32 n) { page.set(n); }});
}
```

Drives `Paginator` from a `u32` state hook initialized to page `5` of `18` (`siblings = 1`), showing both skipped-page ellipses, the outlined active page `5` (`aria-current="page"`), and full `"Previous"` / `"Next"` labels above the `sm` breakpoint.

```cpp
struct PaginationLinkProps {
  bool active = false;
  ButtonSize size = ButtonSize::Icon;
  bool disabled = false;
  Str href;
  Fn<void()> on_click;
  Str classes;
};
```

Configuration shared by `PaginationLink`, `PaginationPrevious`, and `PaginationNext`:

- `active`: marks the current page, switching styling from `ButtonVariant::Ghost` to `ButtonVariant::Outline` and setting `aria-current="page"` and `data-active="true"` (`false` by default).
- `size`: `ButtonSize` preset (`ButtonSize::Icon` by default; `PaginationPrevious` and `PaginationNext` override this to `ButtonSize::Default`).
- `disabled`: marks the anchor disabled (`disabled`, `aria-disabled="true"`), blocking pointer clicks and keyboard focus (`false` by default).
- `href`: destination URL on the `<a>` element (defaults to `"#"` when empty).
- `on_click`: `Fn<void()>` click handler attached when `disabled` is `false`.
- `classes`: utility classes merged after the computed button classes.

```cpp
struct PaginationPartProps {
  Str classes;
};
```

Props shared by `Pagination`, `PaginationContent`, `PaginationItem`, and `PaginationEllipsis`. Its single `classes` field (default empty) appends utility classes after each part's built-in layout or landmark classes so yours win on conflict. Pass `{}` for defaults or `{.classes = "..."}` to override alignment or spacing.

```cpp
template<typename... C> Node* Pagination(const PaginationPartProps& p, C&&... children);
```

Plain builder emitting `<nav role="navigation" aria-label="pagination" data-slot="pagination">` styled with `kPagination` (`mx-auto flex w-full justify-center`). Marks the pagination landmark for assistive technology and centers `PaginationContent` horizontally inside its container.

```cpp
template<typename... C> Node* PaginationContent(const PaginationPartProps& p, C&&... children);
```

Plain builder emitting `<ul data-slot="pagination-content">` styled with `kPaginationContent` (`flex flex-row items-center gap-1`). Arranges `PaginationItem` entries in a horizontal flex row with 4 px spacing between links, ellipses, and navigation buttons.

```cpp
template<typename... C> Node* PaginationItem(const PaginationPartProps& p, C&&... children);
```

Plain builder emitting `<li data-slot="pagination-item">` around a single `PaginationLink`, `PaginationPrevious`, `PaginationNext`, or `PaginationEllipsis` inside `PaginationContent`, preserving semantic list item count and structure for screen readers.

```cpp
template<typename... C> Node* PaginationLink(const PaginationLinkProps& p, C&&... children);
```

Plain builder emitting `<a data-slot="pagination-link" data-active="true|false">` styled with `button_classes(active ? Outline : Ghost, size)`. Sets `href` (defaulting to `"#"`), `aria-current="page"` when `active`, `disabled` and `aria-disabled="true"` when `disabled`, and wires `on_click` otherwise.

```cpp
inline Node* PaginationPrevious(const PaginationLinkProps& p);
```

Convenience builder returning a `PaginationLink` with `ButtonSize::Default`, `kPaginationPrevious` padding, `aria-label="Go to previous page"`, a leading `icons::ChevronLeft` (`rtl:rotate-180`), and a `"Previous"` text label (`hidden sm:block`, visible at `sm` and wider).

```cpp
inline Node* PaginationNext(const PaginationLinkProps& p);
```

Convenience builder returning a `PaginationLink` with `ButtonSize::Default`, `kPaginationNext` padding, `aria-label="Go to next page"`, a `"Next"` text label (`hidden sm:block`, visible at `sm` and wider), and a trailing `icons::ChevronRight` (`rtl:rotate-180`).

```cpp
inline Node* PaginationEllipsis(const PaginationPartProps& p = {});
```

Plain builder emitting `<span aria-hidden="true" data-slot="pagination-ellipsis">` (`size-10`, centered) containing `icons::MoreHorizontal` and an `sr-only` `"More pages"` span to denote skipped page numbers between non-adjacent runs without adding a focus stop.

Example (`links.inc`):

```cpp
#include "ui/components/pagination.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Pagination({},
      PaginationContent({},
          PaginationItem({}, PaginationPrevious({.disabled = true})),
          PaginationItem({}, PaginationLink({.active = true, .href = "#page-1"}, "1")),
          PaginationItem({}, PaginationLink({.href = "#page-2"}, "2")),
          PaginationItem({}, PaginationLink({.href = "#page-3"}, "3")),
          PaginationItem({}, PaginationEllipsis()),
          PaginationItem({}, PaginationLink({.href = "#page-12"}, "12")),
          PaginationItem({}, PaginationNext({.href = "#page-2"}))));
}
```

Composes `Pagination`, `PaginationContent`, `PaginationItem`, disabled `PaginationPrevious`, active and inactive `PaginationLink` entries with explicit `#page-*` anchors, `PaginationEllipsis`, and `PaginationNext` by hand when page links target static URLs or custom routes.

```cpp
inline u32 pagination_range(u32 page, u32 count, u32 siblings, u32* out, u32 cap);
```

Pure 64-bit slot calculator writing 1-based page numbers and `0` sentinels (for ellipses) into `out[0..cap)` and returning the count written (`0` if `count == 0` or `cap == 0`). Clamps `page` to `[1, count]`, lists `1..count` directly when `count <= 2 * siblings + 5`, and otherwise maintains a steady `2 * siblings + 5` slot count so link positions never jump while paging.

Example (`range.inc`):

```cpp
#include "ui/components/pagination.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

u32 example(u32 current, u32 (&pages)[7]) {
  return pagination_range(current, 30, 1, pages, 7);  // zero entries stand for gaps
}
```

Calls `pagination_range(current, 30, 1, pages, 7)` into a 7-entry caller buffer (`2 * 1 + 5 = 7` steady slots), returning the slot count with `0` entries marking skipped-page ellipsis gaps.
