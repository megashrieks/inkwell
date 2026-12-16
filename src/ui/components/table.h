#pragma once
// Table: a native table (display: table layout, so columns size to their content across rows) in
// a horizontally scrolling container, and its parts: TableHeader (thead), TableBody (tbody),
// TableFooter (tfoot), TableRow (tr), TableHead (th), TableCell (td) and TableCaption (caption).
// Each part takes extra classes (merged last) and its children, and returns the element: add
// attributes as on any element (colspan on a cell, data-state="selected" on a row).
//
//   Table({}, TableCaption({}, "A list of your recent invoices."),
//         TableHeader({}, TableRow({}, TableHead({.classes = "w-[100px]"}, "Invoice"),
//                                      TableHead({.classes = "text-end"}, "Amount"))),
//         TableBody({}, TableRow({}, TableCell({.classes = "font-medium"}, "INV001"),
//                                    TableCell({.classes = "text-end"}, "$250.00"))),
//         TableFooter({}, TableRow({}, TableCell({}, "Total"),
//                                      TableCell({.classes = "text-end"}, "$250.00"))));
//
// Roles come from the tags (table, rowgroup, row, columnheader, cell, caption). Table returns the
// scroll container (data-slot table-container); name the table with a TableCaption. A row with
// data-state="selected" takes the selected background. For thousands of rows use DataTable
// (ui/components/data_table.h), which renders only the rows in view.
#include "ui/components/common.h"

namespace iw::ui::components {

constexpr Str kTableContainer = "relative w-full overflow-x-auto";
constexpr Str kTable = "w-full caption-bottom text-sm";
constexpr Str kTableHeader = "[&_tr]:border-b [&_tr]:border-border";
constexpr Str kTableBody = "[&_tr:last-child]:border-0";
constexpr Str kTableFooter = "border-t border-border bg-muted/50 font-medium [&>tr]:last:border-b-0";
constexpr Str kTableRow =
    "border-b border-border transition-colors hover:bg-accent/50 has-aria-expanded:bg-accent/50 data-[state=selected]:bg-muted";
constexpr Str kTableHead =
    "h-9 px-3 text-start align-middle text-xs font-semibold whitespace-nowrap text-muted-foreground "
    "[&:has([role=checkbox])]:pe-0 [&>[role=checkbox]]:translate-y-[2px]";
constexpr Str kTableCell =
    "px-3 py-2 align-middle text-sm text-foreground whitespace-nowrap [&:has([role=checkbox])]:pe-0 "
    "[&>[role=checkbox]]:translate-y-[2px]";
constexpr Str kTableCaption = "mt-4 text-sm text-muted-foreground";

struct TablePartProps {
  Str classes;
};

template<typename... C> Node* Table(const TablePartProps& p, C&&... children) {
  Node* table = el(Tag::Table, detail::merge(kTable, p.classes), detail::child_view(forward<C>(children))...)
                    ->data("slot", "table");
  return div(kTableContainer, table)->data("slot", "table-container");
}
template<typename... C> Node* TableHeader(const TablePartProps& p, C&&... children) {
  return el(Tag::THead, detail::merge(kTableHeader, p.classes), detail::child_view(forward<C>(children))...)
      ->data("slot", "table-header");
}
template<typename... C> Node* TableBody(const TablePartProps& p, C&&... children) {
  return el(Tag::TBody, detail::merge(kTableBody, p.classes), detail::child_view(forward<C>(children))...)
      ->data("slot", "table-body");
}
template<typename... C> Node* TableFooter(const TablePartProps& p, C&&... children) {
  return el(Tag::TFoot, detail::merge(kTableFooter, p.classes), detail::child_view(forward<C>(children))...)
      ->data("slot", "table-footer");
}
template<typename... C> Node* TableRow(const TablePartProps& p, C&&... children) {
  return el(Tag::Tr, detail::merge(kTableRow, p.classes), detail::child_view(forward<C>(children))...)
      ->data("slot", "table-row");
}
template<typename... C> Node* TableHead(const TablePartProps& p, C&&... children) {
  return el(Tag::Th, detail::merge(kTableHead, p.classes), detail::child_view(forward<C>(children))...)
      ->data("slot", "table-head");
}
template<typename... C> Node* TableCell(const TablePartProps& p, C&&... children) {
  return el(Tag::Td, detail::merge(kTableCell, p.classes), detail::child_view(forward<C>(children))...)
      ->data("slot", "table-cell");
}
template<typename... C> Node* TableCaption(const TablePartProps& p, C&&... children) {
  return el(Tag::Caption, detail::merge(kTableCaption, p.classes), detail::child_view(forward<C>(children))...)
      ->data("slot", "table-caption");
}

}  // namespace iw::ui::components
