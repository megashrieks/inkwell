# `ui/components/table.h`

Styled native HTML table primitives (`display: table` layout) wrapped in a horizontally scrollable container.

Every builder in this header is a plain variadic template (call directly without `component`) that takes `(const TablePartProps& p, C&&... children)`, merges `p.classes` last over the default utility string, forwards children through `detail::child_view` (accepting `Node*`, text strings, or slices), and returns the created element so callers can chain attributes such as `->attr("colspan", "2")` or `->data("state", "selected")`. Accessibility roles come directly from the underlying HTML table tags (`table`, `rowgroup`, `row`, `columnheader`, `cell`, `caption`). For virtualized tables with thousands of rows, use `DataTable` (`ui/components/data_table.h`).

Public signatures share core UI types `Node` and `Str`. The rendered example below also uses `div`.

```cpp
struct TablePartProps {
  Str classes;
};
```

Props shared by `Table`, `TableHeader`, `TableBody`, `TableFooter`, `TableRow`, `TableHead`, `TableCell`, and `TableCaption`. Its single `classes` field (default empty) appends utility classes after each part's built-in table styling so yours win on conflict. Pass `{}` for defaults or `{.classes = "..."}` for column alignment or spacing.

```cpp
template<typename... C> Node* Table(const TablePartProps& p, C&&... children);
```

Plain variadic builder emitting `<table data-slot="table">` (`kTable`: `w-full caption-bottom text-sm` merged with `classes`) inside an outer `<div data-slot="table-container">` (`kTableContainer`: `relative w-full overflow-x-auto`). Because `Table` returns the outer scroll container `<div>` while merging `classes` onto the inner `<table>`, name the table with a `TableCaption` child rather than chaining `<table>`-only attributes on the returned container.

```cpp
template<typename... C> Node* TableHeader(const TablePartProps& p, C&&... children);
```

Plain variadic builder emitting `<thead data-slot="table-header">` with `kTableHeader` (`[&_tr]:border-b`) merged with `classes`. Wrap column-header `TableRow` elements inside `TableHeader` so row dividers stay separated from the body.

```cpp
template<typename... C> Node* TableBody(const TablePartProps& p, C&&... children);
```

Plain variadic builder emitting `<tbody data-slot="table-body">` with `kTableBody` (`[&_tr:last-child]:border-0`) merged with `classes`. Removes the bottom border on the final body row so it joins cleanly against a `TableFooter` or container edge.

```cpp
template<typename... C> Node* TableFooter(const TablePartProps& p, C&&... children);
```

Plain variadic builder emitting `<tfoot data-slot="table-footer">` with `kTableFooter` (`border-t bg-muted/50 font-medium [&>tr]:last:border-b-0`) merged with `classes`. Displays summary or total rows in muted tinted emphasis at the bottom of the table.

```cpp
template<typename... C> Node* TableRow(const TablePartProps& p, C&&... children);
```

Plain variadic builder emitting `<tr data-slot="table-row">` with `kTableRow` (`border-b transition-colors hover:bg-muted/50 has-aria-expanded:bg-muted/50 data-[state=selected]:bg-muted`) merged with `classes`. Chain `->data("state", "selected")` on the returned `Node*` to apply the selected row background, or mark an expandable control inside the row with `aria-expanded="true"` to tint the row.

```cpp
template<typename... C> Node* TableHead(const TablePartProps& p, C&&... children);
```

Plain variadic builder emitting `<th data-slot="table-head">` with `kTableHead` (`h-10 px-2 text-start align-middle font-medium whitespace-nowrap text-foreground`, plus checkbox padding/alignment rules `[&:has([role=checkbox])]:pe-0` and `[&>[role=checkbox]]:translate-y-[2px]`) merged with `classes`. Pass alignment classes such as `"text-end"` for numeric columns.

```cpp
template<typename... C> Node* TableCell(const TablePartProps& p, C&&... children);
```

Plain variadic builder emitting `<td data-slot="table-cell">` with `kTableCell` (`p-2 align-middle whitespace-nowrap`, plus the same checkbox padding and vertical-offset rules as `TableHead`) merged with `classes`. Chain `->attr("colspan", ...)` or `->attr("rowspan", ...)` on the returned `Node*` when a cell spans multiple tracks.

```cpp
template<typename... C> Node* TableCaption(const TablePartProps& p, C&&... children);
```

Plain variadic builder emitting `<caption data-slot="table-caption">` with `kTableCaption` (`mt-4 text-sm text-muted-foreground`) merged with `classes`. Because `Table` applies `caption-bottom`, the caption renders centered beneath the table body and footer while providing the table's accessible name.

Example (`stock.inc`):

```cpp
#include "ui/components/table.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("w-96",
      Table({},
          TableCaption({}, "Shelf count by room."),
          TableHeader({},
              TableRow({},
                  TableHead({}, "Shelf"),
                  TableHead({}, "Section"),
                  TableHead({.classes = "text-end"}, "Books"))),
          TableBody({},
              TableRow({},
                  TableCell({.classes = "font-medium"}, "West"),
                  TableCell({}, "Essays"),
                  TableCell({.classes = "text-end"}, "12")),
              TableRow({},
                  TableCell({.classes = "font-medium"}, "North"),
                  TableCell({}, "Reference"),
                  TableCell({.classes = "text-end"}, "28"))->data("state", "selected"),
              TableRow({},
                  TableCell({.classes = "font-medium"}, "South"),
                  TableCell({}, "Poetry"),
                  TableCell({.classes = "text-end"}, "15"))),
          TableFooter({},
              TableRow({},
                  TableCell({}, "Total")->attr("colspan", "2"),
                  TableCell({.classes = "text-end"}, "55")))));
}
```

Renders a complete `Table` combining `TableCaption`, `TableHeader`, `TableBody` (with one selected `TableRow` via `data-state="selected"`), and `TableFooter` (with a two-column `colspan` cell) inside a fixed-width `w-96` container.
