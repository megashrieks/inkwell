#pragma once
// Table (inkwell ui table-demo, and rows selected with checkboxes): a native table whose columns
// size to their content, with a caption, a footer, and selected rows.
#include "example.h"

namespace gallery {

struct Invoice {
  Str id, status, method, amount;
};
inline constexpr Invoice kInvoices[] = {
    {"INV001", "Paid", "Credit Card", "$250.00"},     {"INV002", "Pending", "PayPal", "$150.00"},
    {"INV003", "Unpaid", "Bank Transfer", "$350.00"}, {"INV004", "Paid", "Credit Card", "$450.00"},
    {"INV005", "Paid", "PayPal", "$550.00"},          {"INV006", "Pending", "Bank Transfer", "$200.00"},
    {"INV007", "Unpaid", "Credit Card", "$300.00"},
};

// An amount's cents ("$1,250.00": 125000), and back.
inline u64 invoice_cents(Str amount) {
  u64 c = 0;
  for (usize i = 0; i < amount.len(); i++)
    if (amount.ptr[i] >= '0' && amount.ptr[i] <= '9') c = c * 10 + (u64)(amount.ptr[i] - '0');
  return c;
}
inline Str invoice_amount(u64 cents) {
  char buf[32];
  u32 n = sizeof buf;
  buf[--n] = (char)('0' + cents % 10);
  buf[--n] = (char)('0' + cents / 10 % 10);
  buf[--n] = '.';
  u64 dollars = cents / 100;
  for (u32 digits = 0; digits == 0 || dollars; digits++, dollars /= 10) {
    if (digits && digits % 3 == 0) buf[--n] = ',';
    buf[--n] = (char)('0' + dollars % 10);
  }
  buf[--n] = '$';
  return fmt("%.*s", (int)(sizeof buf - n), buf + n);
}

inline Node* TableDemo() {
  u64 total = 0;
  for (const Invoice& inv : kInvoices) total += invoice_cents(inv.amount);
  return Table({}, TableCaption({}, "A list of your recent invoices."),
               TableHeader({},
                           TableRow({}, TableHead({.classes = "w-[100px]"}, "Invoice"), TableHead({}, "Status"),
                                    TableHead({}, "Method"), TableHead({.classes = "text-end"}, "Amount"))),
               TableBody({}, map(Slice<const Invoice>(kInvoices, IW_COUNT(kInvoices)), [&](const Invoice& inv) {
                           return TableRow({}, TableCell({.classes = "font-medium"}, inv.id),
                                           TableCell({}, inv.status),
                                           TableCell({}, inv.method), TableCell({.classes = "text-end"}, inv.amount))
                               ->key(inv.id);
                         })),
               TableFooter({},
                           TableRow({}, TableCell({}, "Total")->attr("colspan", "3"),
                                    TableCell({.classes = "text-end"}, invoice_amount(total)))));
}

// Rows selected with checkboxes: a selected row has data-state=selected, the header checkbox selects
// all, or none when all are selected, and is indeterminate while some are.
inline Node* TableSelection() {
  constexpr u32 n = IW_COUNT(kInvoices), all = (1u << n) - 1;
  StateHandle<u32> sel = use_state(0b0000101u);
  u32 mask = sel.get();
  return Table({}, TableCaption({}, fmt("%u of %u row(s) selected.", (u32)__builtin_popcount(mask), n)),
               TableHeader({},
                           TableRow({},
                                    TableHead({.classes = "w-8"},
                                              Checkbox({.checked = mask == all,
                                                            .indeterminate = mask && mask != all,
                                                            .label = "Select all",
                                                            .on_checked_change = [sel](bool) { sel.set(sel.get() == all ? 0 : all); }})),
                                    TableHead({}, "Invoice"), TableHead({}, "Status"),
                                    TableHead({.classes = "text-end"}, "Amount"))),
               TableBody({}, repeat(n, [&](u32 i) {
                           const Invoice& inv = kInvoices[i];
                           bool on = mask >> i & 1;
                           Node* row = TableRow({}, TableCell({}, Checkbox({.checked = on,
                                                                                    .label = fmt("Select %.*s", (int)inv.id.len(),
                                                                                                    inv.id.ptr),
                                                                                    .on_checked_change = [sel, i](bool) {
                                                                                      sel.set(sel.get() ^ (1u << i));
                                                                                    }})),
                                                TableCell({.classes = "font-medium"}, inv.id), TableCell({}, inv.status),
                                                TableCell({.classes = "text-end"}, inv.amount))
                                           ->key(i);
                           return on ? row->data("state", "selected") : row;
                         })));
}

inline Node* TableExamples() {
  return div(kExampleList, example("Demo", component(TableDemo)), example("Selection", component(TableSelection)));
}

// The invoices in a DataTable sorted by comparison (no sort keys), with its loading and empty states.
inline constexpr DataTableColumn kInvoiceColumns[] = {
    {.title = "Invoice", .width = 120, .sortable = true, .hideable = false, .cell_classes = "font-medium"},
    {.title = "Status", .width = 120, .sortable = true},
    {.title = "Method", .width = 160, .sortable = true},
    {.title = "Amount", .width = 120, .sortable = true, .align_end = true},
};

inline Str invoice_field(u32 item, u32 column) {
  const Invoice& inv = kInvoices[item];
  return column == 0 ? inv.id : column == 1 ? inv.status : column == 2 ? inv.method : inv.amount;
}

inline i32 invoice_compare(u32 a, u32 b, u32 column) {
  Str x = invoice_field(a, column), y = invoice_field(b, column);
  for (usize i = 0; i < x.len() && i < y.len(); i++)
    if (x[i] != y[i]) return (u8)x[i] < (u8)y[i] ? -1 : 1;
  return x.len() < y.len() ? -1 : x.len() > y.len() ? 1 : 0;
}

inline Node* DataTableStatesDemo() {
  StateHandle<bool> loading = use_state(false);
  StateHandle<bool> empty = use_state(false);
  DataTableHandle table = use_data_table({.columns = Slice<const DataTableColumn>(kInvoiceColumns, 4),
                                              .count = empty.get() ? 0u : (u32)IW_COUNT(kInvoices),
                                              .compare = [](u32 a, u32 b, u32 c) { return invoice_compare(a, b, c); }});
  return div(
      "flex w-full flex-col gap-4",
      div("flex items-center gap-6",
             div("flex items-center gap-2",
                    Switch({.checked = loading.get(), .id = "data-table-loading",
                                .on_checked_change = [loading](bool on) { loading.set(on); }}),
                    Label({.for_id = "data-table-loading"}, "Loading")),
             div("flex items-center gap-2",
                    Switch({.checked = empty.get(), .id = "data-table-empty",
                                .on_checked_change = [empty](bool on) { empty.set(on); }}),
                    Label({.for_id = "data-table-empty"}, "No data")),
             DataTableColumnsMenu(table, {})),
      DataTable({.table = table,
                     .cell = [](u32 item, u32 column) { return txt("", invoice_field(item, column)); },
                     .loading = loading.get(),
                     .classes = "h-[340px] rounded-md border",
                     .aria_label = "Invoices"}),
      txt("text-sm text-muted-foreground",
              fmt("%llu of %u row(s) selected. Shift+click a header to add a sort level.",
                     (unsigned long long)table.selected(), table.rows())));
}

}  // namespace gallery
