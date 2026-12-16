#pragma once
// Virtualized lists and tables (ui/virtual_list.h): only the rows near the viewport exist as
// elements, so these lists mount and scroll like short ones.
//   - 100,000 files: a selection (click, Shift, Ctrl or Cmd, the keyboard), type-to-select, jumps.
//   - A chat of 2,000 messages of measured heights that stays at its end while messages arrive.
//   - Contacts in groups whose header stays pinned at the top, pushed up by the next one.
//   - the component guide's data table demo on 10,000 payments: sortable and resizable columns, selectable
//     rows, a filter.
#include <stdio.h>

#include "section.h"
#include "ui/virtual_list.h"

namespace gallery {

// Thousands separators: 100000 -> "100,000".
inline Str grouped(u64 n) {
  char digits[24];
  int len = snprintf(digits, sizeof digits, "%llu", (unsigned long long)n);
  char out[32];
  int k = 0;
  for (int i = 0; i < len; i++) {
    if (i && (len - i) % 3 == 0) out[k++] = ',';
    out[k++] = digits[i];
  }
  return str(Str(out, (usize)k));
}

// ---------------------------------------------------------------------------------------------
// 100,000 files

constexpr u32 kFileRows = 100000;
inline const char* const kFileWords[] = {
    "alpha", "bravo",  "charlie", "delta",   "echo",  "foxtrot", "golf",   "hotel",   "india",
    "juliet", "kilo",  "lima",    "mike",    "november", "oscar", "papa",  "quebec",  "romeo",
    "sierra", "tango", "uniform", "victor",  "whiskey", "xray",  "yankee", "zulu",
};

// The name of file i, in a buffer valid until the next call.
inline Str file_name(u32 i) {
  static char buf[48];
  int n = snprintf(buf, sizeof buf, "%s-%05u.txt", kFileWords[(i * 7u + i / 26u) % 26u], i);
  return Str(buf, (usize)n);
}

inline Node* FileRow(u32 i) {
  u32 kb = (i * 2654435761u) % 9000u + 1;
  return div("flex h-9 items-center gap-2 rounded-md px-2 text-sm hover:bg-accent/50 aria-selected:bg-accent "
                "aria-selected:text-accent-foreground group-focus-visible/vlist:data-cursor:ring-2 "
                "group-focus-visible/vlist:data-cursor:ring-ring/50",
                icon("size-4 shrink-0 text-muted-foreground", i % 9 ? icons::FileText : icons::Folder),
                txt("min-w-0 flex-1 truncate", str(file_name(i))),
                txt("shrink-0 text-xs text-muted-foreground tabular-nums", fmt("%u KB", kb)));
}

inline Node* FilesDemo() {
  VirtualListHandle list = use_virtual_list();
  StateHandle<Selection> sel = use_selection();
  StateHandle<IndexRange> shown = use_state(IndexRange{});
  StateHandle<u32> opened = use_state(kNoIndex);
  const Selection& s = sel.get();
  IndexRange v = shown.get();
  auto jump = [&](Str label, u32 row) {
    return Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm, .on_click = [list, row] {
                         list.scroll_to_index(row, ScrollAlign::Center);
                         list.focus();
                       }},
                  label);
  };
  Str status;
  if (!v.empty()) {
    Str a = grouped(v.start + 1), b = grouped(v.end), n = grouped(kFileRows);
    status = fmt("Rows %.*s to %.*s of %.*s", (int)a.len(), a.ptr, (int)b.len(), b.ptr, (int)n.len(), n.ptr);
  }
  Str picked = s.empty() ? Str("Nothing selected") : fmt("%llu selected", (unsigned long long)s.size());
  Str open = opened.get() == kNoIndex ? Str("Double click or Enter opens a file.")
                                       : fmt("Opened %.*s", (int)file_name(opened.get()).len(), file_name(opened.get()).ptr);
  return div(
      "flex w-full max-w-md flex-col gap-3",
      div("flex items-center gap-2", jump("Top", 0), jump("Middle", kFileRows / 2), jump("Bottom", kFileRows - 1)),
      VirtualList({.count = kFileRows,
                       .row = [](u32 i) { return FileRow(i); },
                       .row_height = 36,
                       .classes = "h-80 rounded-md border p-1 outline-none focus-visible:ring-[3px] focus-visible:ring-ring/50",
                       .handle = list,
                       .selection = sel,
                       .label = [](u32 i) { return file_name(i); },
                       .on_activate = [opened](u32 i) { opened.set(i); },
                       .on_visible = [shown](IndexRange r) { shown.set(r); },
                       .aria_label = "Files"}),
      div("flex items-center justify-between text-xs text-muted-foreground", txt("tabular-nums", status),
             txt("tabular-nums", picked)),
      el(Tag::P, "text-xs text-muted-foreground", open));
}

// ---------------------------------------------------------------------------------------------
// Chat: measured heights, stuck to the end

inline const char* const kChatWords[] = {
    "the", "list", "measures", "each", "message", "after", "layout", "and", "keeps", "its", "end", "in", "view",
    "while", "new", "ones", "arrive", "scroll", "up", "to", "read", "older", "messages", "without", "being", "pulled",
    "back", "down", "rows", "wrap", "at", "any", "width",
};

// Message i: 3 to 60 words.
inline Str chat_text(u32 i) {
  u32 seed = i * 2654435761u + 12345u;
  u32 words = 3 + (seed >> 7) % 58;
  char buf[640];
  usize k = 0;
  for (u32 w = 0; w < words; w++) {
    seed = seed * 1664525u + 1013904223u;
    Str word = cstr(kChatWords[(seed >> 9) % IW_COUNT(kChatWords)]);
    if (k + word.len() + 1 > sizeof buf) break;
    if (w) buf[k++] = ' ';
    memcpy(buf + k, word.ptr, word.len());
    k += word.len();
  }
  return str(Str(buf, k));
}

inline Node* ChatRow(u32 i) {
  bool mine = (i * 2246822519u >> 5) % 3 == 0;
  return div(mine ? Str("flex justify-end px-3 py-1.5") : Str("flex justify-start px-3 py-1.5"),
                div(mine ? Str("max-w-[75%] rounded-lg bg-primary px-3 py-2 text-sm text-primary-foreground")
                            : Str("max-w-[75%] rounded-lg bg-muted px-3 py-2 text-sm"),
                       chat_text(i)));
}

inline Node* ChatDemo() {
  StateHandle<u32> count = use_state<u32>(2000);
  VirtualListHandle list = use_virtual_list();
  u32 n = count.get();
  return div("flex w-full max-w-md flex-col gap-3",
                VirtualList({.count = n,
                                 .stick_to_bottom = true,
                                 .row = [](u32 i) { return ChatRow(i); },
                                 .estimate = 64,
                                 .padding_top = 6,
                                 .padding_bottom = 6,
                                 .classes = "h-80 rounded-md border",
                                 .handle = list,
                                 .aria_label = "Messages"}),
                div("flex items-center gap-2",
                       Button({.size = ButtonSize::Sm, .on_click = [count] { count.set(count.get() + 1); }}, "New message"),
                       Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm, .on_click = [count] {
                                     count.set(count.get() + 25);
                                   }},
                              "25 new messages"),
                       txt("ml-auto text-xs text-muted-foreground", fmt("%u messages", n))));
}

// ---------------------------------------------------------------------------------------------
// Contacts: sticky group headers

constexpr u32 kContactsPerLetter = 80;
constexpr u32 kContactRows = 26 * (kContactsPerLetter + 1);  // a header and 80 contacts per letter

inline Node* ContactRow(u32 i) {
  u32 letter = i / (kContactsPerLetter + 1), k = i % (kContactsPerLetter + 1);
  if (!k)
    return div("flex h-8 items-center border-b bg-muted px-3 text-xs font-medium text-muted-foreground",
                  fmt("%c", 'A' + letter));
  const char* word = kFileWords[letter];
  return div("flex h-11 items-center gap-3 px-3 text-sm",
                div("flex size-7 shrink-0 items-center justify-center rounded-full bg-secondary text-xs font-medium",
                       fmt("%c%u", 'A' + letter, k % 10)),
                div("flex min-w-0 flex-col",
                       txt("truncate font-medium", fmt("%c%s %u", word[0] - 32, word + 1, k)),
                       txt("truncate text-xs text-muted-foreground", fmt("%s.%u@example.com", word, k))));
}

inline Node* ContactsDemo() {
  return div("w-full max-w-md",
                VirtualList({.count = kContactRows,
                                 .row = [](u32 i) { return ContactRow(i); },
                                 .estimate = 44,
                                 .classes = "h-80 rounded-md border",
                                 .group_header = [](u32 i) { return i - i % (kContactsPerLetter + 1); },
                                 .aria_label = "Contacts"}));
}

// ---------------------------------------------------------------------------------------------
// Data table (the component guide's data-table-demo: payments)

constexpr u32 kPayments = 10000;

inline const char* const kPaymentStatus[] = {"pending", "processing", "success", "failed"};

// Each old row consumed 11 steps of the same generator. Compose affine steps modulo 2^32
// to seek straight to any row, one lookup per hexadecimal digit of its index.
struct PaymentJump {
  u32 mul = 1, add = 0;
  constexpr u32 apply(u32 x) const { return x * mul + add; }
  constexpr PaymentJump then(PaymentJump next) const { return {mul * next.mul, next.apply(add)}; }
};
inline constexpr PaymentJump kPaymentStep{1664525u, 1013904223u};
inline constexpr struct PaymentJumps {
  PaymentJump digits[4][16];
  constexpr PaymentJumps() {
    PaymentJump stride;
    for (u32 i = 0; i < 11; ++i) stride = stride.then(kPaymentStep);
    for (auto& digit : digits) {
      PaymentJump jump;
      for (auto& entry : digit) {
        entry = jump;
        jump = jump.then(stride);
      }
      stride = jump;
    }
  }
} kPaymentJumps{};
static_assert(kPayments <= 0x10000);

struct PaymentEmail {
  u32 name_index, number;
  Str write(char (&buf)[40]) const {
    static constexpr Str names[] = {"abe", "ana", "carmella", "ivy", "jo", "ken", "liam", "monserrat", "noor", "silas"};
    Str name = names[name_index];
    memcpy(buf, name.ptr, name.len());
    char* p = buf + name.len();
    if (number >= 100) *p++ = (char)('0' + number / 100);
    if (number >= 10) *p++ = (char)('0' + number / 10 % 10);
    *p++ = (char)('0' + number % 10);
    constexpr char domain[] = "@example.com";
    memcpy(p, domain, sizeof domain);
    return Str(buf, (usize)(p - buf) + sizeof domain - 1);
  }
  u32 sort_key() const {
    // Decimal digits precede '@': e.g. "100@" < "10@" < "1@".
    u32 digits = number >= 100 ? (number / 100 << 8) | (number / 10 % 10 << 4) | number % 10
               : number >= 10  ? (number / 10 << 8) | (number % 10 << 4) | 15
                               : (number << 8) | 255;
    return (name_index << 12) | digits;
  }
};

struct Payment {
  u32 first;
  constexpr u32 amount_cents() const { return 100 + (first >> 8) % 99900; }
  u32 status() const { return (kPaymentStep.apply(first) >> 12) % 4; }
  u32 email_seed() const { return kPaymentStep.apply(kPaymentStep.apply(first)); }
  PaymentEmail email() const {
    static constexpr u8 name_order[] = {5, 0, 7, 9, 2, 4, 3, 8, 6, 1};
    u32 seed = email_seed();
    return {name_order[(seed >> 10) % IW_COUNT(name_order)], (seed >> 4) % 1000};
  }
  Str id(char (&buf)[9]) const {
    constexpr char alnum[] = "abcdefghijklmnopqrstuvwxyz0123456789";
    u32 seed = email_seed();
    for (u32 k = 0; k < 8; ++k) {
      seed = kPaymentStep.apply(seed);
      buf[k] = alnum[(seed >> 11) % 36];
    }
    buf[8] = 0;
    return Str(buf, 8);
  }
};

constexpr Payment payment_at(u32 i) {
  u32 seed = 7;
  for (const auto& digit : kPaymentJumps.digits) {
    seed = digit[i & 15].apply(seed);
    i >>= 4;
  }
  return {kPaymentStep.apply(seed)};
}

inline const DataTableColumn kPaymentColumns[] = {
    {.title = "Status", .width = 130, .sortable = true, .cell_classes = "capitalize"},
    {.title = "Email", .width = 260, .min_width = 120, .sortable = true, .hideable = false, .cell_classes = "lowercase"},
    {.title = "Amount", .width = 120, .sortable = true, .align_end = true, .cell_classes = "font-medium"},
    {.title = "ID", .width = 120, .cell_classes = "font-mono text-xs text-muted-foreground"},
};

// Sort keys: the status, the email (in string order: PaymentEmail::sort_key) and the amount.
inline u64 payment_sort_key(u32 item, u32 column) {
  Payment p = payment_at(item);
  return column == 0 ? p.status() : column == 1 ? p.email().sort_key() : p.amount_cents();
}

inline bool payment_matches(u32 item, Str query) {
  char email[40];
  return find(payment_at(item).email().write(email), query) >= 0;
}

inline Str payment_label(u32 item) {
  static char email[40];  // type-to-select reads it before the next call
  return payment_at(item).email().write(email);
}

inline Node* payment_cell(u32 item, u32 column) {
  Payment p = payment_at(item);
  if (column == 0) return txt("", cstr(kPaymentStatus[p.status()]));
  if (column == 1) {
    char email[40];
    return txt("", str(p.email().write(email)));
  }
  if (column == 2) return txt("", fmt("$%u.%02u", p.amount_cents() / 100, p.amount_cents() % 100));
  char id[9];
  return txt("", str(p.id(id)));
}

// 10,000 payments: sorting (Shift+click adds a level), the email filter, column visibility and a
// selection that follows its payments through sorts and filters.
inline Node* DataTableDemo() {
  DataTableHandle table =
      use_data_table({.columns = Slice<const DataTableColumn>(kPaymentColumns, IW_COUNT(kPaymentColumns)),
                          .count = kPayments,
                          .sort_key = [](u32 item, u32 column) { return payment_sort_key(item, column); },
                          .filter = [](u32 item, Str query) { return payment_matches(item, query); }});
  return div(
      "flex w-full flex-col gap-4",
      div("flex items-center gap-2", DataTableFilter(table, {.placeholder = "Filter emails..."}),
             DataTableColumnsMenu(table, {.label = "Table options", .heading = "Visible columns"},
                                  DropdownMenuSeparator({}),
                                  DropdownMenuItem({.disabled = !table.selected(),
                                                    .on_select = [table](Event&) { table.clear_selection(); }},
                                                   "Clear selection"))),
      DataTable({.table = table,
                     .cell = [](u32 item, u32 column) { return payment_cell(item, column); },
                     .label = [](u32 item) { return payment_label(item); },
                     .classes = "h-[420px] rounded-md border",
                     .aria_label = "Payments"}),
      div("flex items-center justify-end space-x-2",
             div("flex-1 text-sm text-muted-foreground",
                    fmt("%llu of %u row(s) selected.", (unsigned long long)table.selected(), table.rows()))));
}

// The app owns the selection: marks kept with the payments (they follow any order), drawn by
// row_state; presses map to rows with index_of. The email column fills the width the amount leaves;
// the amount's edge resizes it up to max_width. `.multiple`: several rows can be marked
// (aria-multiselectable).
inline const TableColumn kMarkedColumns[] = {
    {.title = "Email", .width = 160, .min_width = 160, .resizable = false, .fill = true, .head_classes = "h-8"},
    {.title = "Amount", .width = 120, .min_width = 80, .align_end = true, .cell_classes = "font-medium",
     .head_classes = "h-8", .max_width = 240},
};

struct PaymentMarks {
  Array<u8> marked;  // by payment
  u32 count = 0, cursor = kNoIndex;
  u64 version = 0;
};

inline Node* MarkedTableDemo() {
  VirtualListHandle list = use_virtual_list();
  Ref<PaymentMarks> marks = use_ref(PaymentMarks{});
  StateHandle<u64> version = use_state<u64>(0);
  PaymentMarks& m = marks.get();
  if (!m.marked.len) m.marked.resize(kPayments);
  return div(
      "flex w-full flex-col gap-4",
      div("contents",
             VirtualTable({.columns = Slice<const TableColumn>(kMarkedColumns, IW_COUNT(kMarkedColumns)),
                               .count = kPayments,
                               .row_height = 36,
                               .cell =
                                   [](u32 row, u32 col) -> Node* {
                                     Payment p = payment_at(row);
                                     char email[40];
                                     if (col == 0) return txt("", str(p.email().write(email)));
                                     return txt("", fmt("$%u.%02u", p.amount_cents() / 100, p.amount_cents() % 100));
                                   },
                               .row_state =
                                   [marks](u32 row) -> u32 {
                                     const PaymentMarks& m = marks.get();
                                     return (m.marked[row] ? kRowStateSelected : 0u) | (m.cursor == row ? kRowStateCursor : 0u);
                                   },
                               .row_state_version = version.get(),
                               .handle = list,
                               .multiple = true,
                               .classes = "h-[320px] rounded-md border",
                               .row_classes = "data-cursor:ring-1 data-cursor:ring-inset data-cursor:ring-ring",
                               .aria_label = "Marked payments"}))
          ->on(EventType::PointerDown,
               [list, marks, version](Event& e) {
                 u32 row = list.index_of(e.target);
                 if (row == kNoIndex || e.button != platform::MouseButton::Left) return;
                 PaymentMarks& m = marks.get();
                 m.marked[row] = !m.marked[row];
                 m.count += m.marked[row] ? 1 : (u32)-1;
                 m.cursor = row;
                 version.set(version.get() + 1);
               }),
      div("text-sm text-muted-foreground", fmt("%u of %u payment(s) marked. Click a row to mark it.", m.count, kPayments)));
}

}  // namespace gallery
