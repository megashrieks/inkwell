# `ui/components/data_table.h`

A data table shows many records in rows and columns, with the tools people
expect around them: a click on a column's title sorts the rows by it, a field
above the table filters them, a menu hides and shows columns, and a checkbox
at the start of each row selects it. It stays fast with a million rows,
because only the rows in view exist: as you scroll, the same few row elements
show other records.

Use [Table](table.md) when every row should exist at once and the columns fit
their content, such as the six lines of an invoice. Use `DataTable` when the
rows are many, or when people need to sort, filter or select them.

Three steps make a table. `use_data_table` keeps the table's state and returns
a handle to it. `DataTable` draws the table from that handle, and
`DataTableFilter` and `DataTableColumnsMenu` draw a filter field and a menu of
columns from the same handle. The `catalog.inc` example below takes all three
steps.

The table never sees your records. Your data are items, numbered 0, 1, 2 and
so on in your own order, and the table works with these numbers only. The rows
are the items that pass the filter, in the sort order. Every function you give
the table receives items, never rows: sort a price list so that item 3 comes
first, and the function that draws a cell still receives 3 for that first row.
Columns work the same way: column 2 is always the third entry of your array of
columns, also when a column before it is hidden.

```cpp
struct DataTableOrder {
  u32 size() const;
  u32 at(u32 row) const;
  void build(u32 n, Slice<const TableSort> sorts, Str query, const Fn<bool(u32 item, Str query)>& filter, const Fn<u64(u32 item, u32 column)>& key, const Fn<i32(u32 a, u32 b, u32 column)>& compare);
};
```

The rows of a table, worked out without drawing anything: which items pass the
filter, and in which order. `DataTable` keeps one inside, so most apps never
make one. Make one yourself to test your filter and sort functions, or to time
them over a million items, as `order.inc` below does with 5 items.

`build` works out the rows from these parameters, in order:

| Parameter | What it is |
|---|---|
| `n` | The number of items |
| `sorts` | The sort levels, the first one deciding first. Each is a `TableSort`: a column and a direction. Levels whose direction is `SortDirection::None` are skipped, and only the first 8 of the others count |
| `query` | The text the filter receives, such as what a person typed in the filter field |
| `filter` | Whether an item shows for the query. It runs for every item, also when the query is empty. An empty function shows every item |
| `key` | The sort key: a 64-bit number for an item in a column. Ascending puts small numbers first |
| `compare` | Used when `key` is empty: a negative number when item `a` goes before item `b` in the column, a positive one when `b` goes first, and 0 when they tie |

Then `size()` is the number of rows, and `at(row)` is the item that a row
shows. With neither `key` nor `compare`, the rows keep the order of the items.
When every item passes and nothing sorts, the order stores no list at all, and
`at(5)` simply returns 5. The order also keeps its memory from one `build` to
the next, so building again allocates nothing once its arrays are large
enough.

Sorts are stable: rows that tie keep the order of their items, in both
directions. With `key`, each level is a counting sort over the 8 bytes of the
keys, one pass per byte, and a byte that has the same value in every key
skips its pass: prices below 65,536 cents need at most 2 of the 8 passes.
Without `key`, `compare` runs a merge sort, which is stable too.

Example (`order.inc`):

```cpp
#include "ui/components/data_table.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

u32 example() {
  static constexpr u32 kPrices[] = {40, 15, 99, 15, 60};
  const TableSort cheapest_first{.column = 0, .direction = SortDirection::Ascending};
  DataTableOrder order;
  order.build(5, {&cheapest_first, 1}, "",
              [](u32 item, Str) { return kPrices[item] < 90; },
              [](u32 item, u32) -> u64 { return kPrices[item]; }, {});
  return order.at(0);  // 1: the rows are the items 1, 3, 0 and 4
}
```

Five prices, filtered and sorted with no table at all. `kPrices` holds them.
It is `static constexpr`, so it lives as long as the program, and the
functions below can read it.

`cheapest_first` is one sort level: `.column = 0`, the first column, and
`SortDirection::Ascending`, smallest first. `{&cheapest_first, 1}` hands
`build` a slice of levels: the address of the first level and how many there
are. `""` is the query, an empty `Str`, the library's type for a piece of
text.

The next two arguments are lambdas, small functions written in place. `[]`
holds what a lambda captures from around it, nothing here, and then come its
parameters and its body. The first lambda is the filter: it keeps prices under
90, so item 2, at 99, drops out. Its second parameter, the query, has no name,
because the filter does not use it. The second lambda is the key: `-> u64`
says that it returns a `u64`, and it returns the price whatever the column.
The last argument, `{}`, is an empty compare function.

`build(5, ...)` leaves 4 rows: item 1 and item 3, both at 15, in item order
because the sort is stable, then item 0 at 40 and item 4 at 60. So
`order.at(0)` returns 1, and `order.size()` would return 4. Every key is below
256, so only 1 of the 8 byte passes runs.

```cpp
struct DataTableColumn {
  Str title;
  f32 width = 160;
  f32 min_width = 48;
  bool sortable = false;
  bool hideable = true;
  bool resizable = true;
  bool align_end = false;
  bool hidden = false;
  Str cell_classes;
};
```

One column of the table. Put the columns in an array that lasts as long as the
table, such as a `constexpr` array outside any function, and name the fields
you set: `{.title = "Price", .width = 120, .sortable = true, .align_end = true}`.

| Field | What it does | Default |
|---|---|---|
| `title` | The words in the column's header, and the column's name in the columns menu | none |
| `width` | The column's width when the table starts, in px. A width of 0 or less, or one that is not a number, becomes 160, and a width under `min_width` becomes `min_width` | `160` |
| `min_width` | The narrowest that a drag can make the column, in px. 0 or less, or a value that is not a number, becomes 48 | `48` |
| `sortable` | Lets a click on the header sort the rows by this column. It works only when `DataTableOptions` has a `sort_key` or a `compare`: with neither, no header sorts | `false` |
| `hideable` | Lists the column in `DataTableColumnsMenu`, with a checkbox that hides and shows it | `true` |
| `resizable` | Gives the header a grip on its end edge, 6 px wide, that a person drags to change the width | `true` |
| `align_end` | Puts the header and the cells at the end of the column: the right edge, or the left edge in a right-to-left table. Use it for numbers, so that their digits line up | `false` |
| `hidden` | Starts the column hidden. A person shows it again from the columns menu, so leave `hideable` on: with `.hideable = false` as well, only your own code can show it, with `set_visible` | `false` |
| `cell_classes` | Classes added to the column's cells but not to its header, such as `"font-mono"` for codes | none |

The table remembers a width that a person drags until the array of columns
changes: then every column starts again from its `width`.

```cpp
struct DataTableOptions {
  Slice<const DataTableColumn> columns;
  u32 count = 0;
  u64 version = 0;
  Fn<u64(u32 item, u32 column)> sort_key{};
  Fn<i32(u32 a, u32 b, u32 column)> compare{};
  // runs for every item on each rebuild, empty query included; query is valid during the call
  Fn<bool(u32 item, Str query)> filter{};
  Fn<u64(u32 item)> key{};
  bool selectable = true;
  bool multiple = true;
};
```

What `use_data_table` builds the table from: your columns, the number of
items, and the functions that sort, filter and name them. Name the fields you
set, as `catalog.inc` below does.

| Field | What it does | Default |
|---|---|---|
| `columns` | Your columns, as a slice: `{kColumns, IW_COUNT(kColumns)}`, where `IW_COUNT` counts the elements of the array. The table keeps the address, not a copy, so the array must outlast the table. A slice of another array, or of another length, starts the table over: no sort, and every column back to its own `width` and `hidden` | none |
| `count` | The number of items. The table asks your functions about items 0 to `count - 1` | `0` |
| `version` | A number to change when your items change, such as by adding 1 after an edit. The table then filters and sorts the rows again, as it does when `count` changes | `0` |
| `sort_key` | A 64-bit number for an item in a column. The rows sort by these numbers, small ones first when ascending. This is the fast way, by counting sorts | none |
| `compare` | Used when `sort_key` is empty: it compares two items in a column, negative when the first goes first, positive when the second does, and 0 when they tie | none: with neither, no column sorts |
| `filter` | Whether an item shows for the text in the filter field | none: every item shows |
| `key` | A number that names a record for its whole life, such as its id in your database. No two items may have the same one | none |
| `selectable` | The checkbox column and the selection of rows. With `false` the table has neither, and a screen reader calls it a table instead of a grid | `true` |
| `multiple` | With `false`, at most one row is selected, and the header has no box that selects all | `true` |

The filter runs for every item each time the table works out its rows: when
the query, the sort, `version`, `count` or the filter function changes. It runs
with an empty query too, so return `true` there to show the item:
`[](u32 i, Str q) { return !q.len() || matches(i, q); }`. A filter written for
typed text only, such as `[](u32 i, Str q) { return q.len() && matches(i, q); }`,
starts the table with no rows, and a debug build logs a message, once, that
names the file and line of your `use_data_table` call. Return `false` on
purpose to drop a record, such as one your app marked as removed. The query
lasts only during the call, so copy it, as `String(q)` does, to keep it.

When the filter hides a selected row, the row leaves the selection, and it
comes back unselected: select Fern in `catalog.inc` below, type Mint in the
field, clear the field, and nothing is selected.

When `version` or `count` changes, `key` decides what happens to the
selection. Say the rows are b.txt, c.txt and d.txt, with b.txt selected, and a
refresh adds a.txt in front of them and bumps `version`. With a `key`, b.txt
stays selected on its new row, row 1. Without one, the selection is cleared,
because the table cannot tell which item b.txt became.

The table compares each function with the one of the last render, byte by
byte, with what the function captures. A filter that captures `min_price`
filters again by itself when `min_price` goes from 10 to 20, with no `version`
bump. A lambda that captures nothing is the same at every render, and costs
nothing.

```cpp
struct DataTableProps {
  DataTableHandle table;
  Fn<Node*(u32 item, u32 column)> cell{};
  Fn<Str(u32 item)> label{};
  Fn<void(u32 item)> on_activate{};
  bool loading = false;
  bool recycle = true;
  f32 row_height = 37;
  u64 version = 0;
  Str empty = "No results.";
  Str classes;
  Str row_classes;
  Str aria_label;
};
```

What `DataTable` draws: the handle, the function that draws a cell, and the
box around the table.

| Field | What it does | Default |
|---|---|---|
| `table` | The handle that `use_data_table` returned | none |
| `cell` | Draws what one cell shows. It receives an item and a column and returns a node, such as `txt("", name)`: `txt` builds a line of words, with its classes first. The table puts that node in a cell with 8 px of padding, and cuts off text that does not fit with three dots. `nullptr` leaves the cell empty | none: every cell is empty |
| `label` | The words of an item for typing to find it: with the table focused, typing `ba` selects the next row whose label starts with those letters, in capitals or not, such as Basil. A pause of more than a second starts a new search | none |
| `on_activate` | Runs with the item when a person presses Enter on a row or double-clicks it, such as to open the record | none |
| `loading` | Covers the rows with 6 pulsing placeholder bars, and tells screen readers the table is busy. The selection stays as it is: the box that selects all is disabled, and clicks and keys do not change the selection | `false` |
| `recycle` | Reuses row elements as rows scroll in and out, so scrolling allocates nothing | `true` |
| `row_height` | The height of every row, in px. 37 fits one line of 14 px text with its padding and the line under it. 0 measures each row instead, which is slower | `37` |
| `version` | A number to change when what the cells show changes while the items stay the same, such as a currency that the cell function reads from a global variable | `0` |
| `empty` | The words shown in a band 96 px tall under the header when no row is left, such as when the filter matches nothing. An empty `Str` shows nothing | `"No results."` |
| `classes` | Classes for the table's box. Give it a height, such as `h-[420px]`, because the rows scroll inside it, and usually `rounded-md border` | none |
| `row_classes` | Classes added to every row | none |
| `aria_label` | The table's name for screen readers, such as `"Payments"` | none |

`recycle` hands a row's element to whichever item scrolls into its place. That
is fast, but state kept inside a row moves with the element: type in a text
field in the row of item 5, scroll, and the text shows in another item's row.
Set `.recycle = false` when cells keep state like that. Each row then keeps
its own element, which follows its item through sorts and filters.

The table draws a row again when its item, its selection or the cell function
changes. It compares the cell function byte by byte, with what it captures, at
every render: a cell function that captures a `bold` flag draws every row
again when the flag changes, with no `version` bump.

```cpp
struct DataTableFilterProps {
  Str placeholder = "Filter...";
  Str classes;
};
```

The hint and the classes of `DataTableFilter`. The field is 36 px tall and
takes the width it gets, up to its maximum.

| Field | What it does | Default |
|---|---|---|
| `placeholder` | The hint that the field shows while it is empty, such as `"Filter emails..."` | `"Filter..."` |
| `classes` | Classes added after the field's own, which include `max-w-sm`, at most 384 px wide. `"max-w-xs"` replaces it, for at most 320 px | none |

```cpp
struct DataTableColumnsMenuProps {
  Str label = "Columns";
  Str heading = "Toggle columns";
  Str classes;
};
```

The words and the classes of `DataTableColumnsMenu`. Pass `{}` to keep all
three defaults, as `catalog.inc` below does.

| Field | What it does | Default |
|---|---|---|
| `label` | The words on the button that opens the menu | `"Columns"` |
| `heading` | The small heading at the top of the menu. An empty `Str` leaves it out | `"Toggle columns"` |
| `classes` | Classes added to the button after `ms-auto`, the class that pushes the button to the end of a row | none |

```cpp
inline DataTableHandle use_data_table(const DataTableOptions& o, Site site = Site());
```

Makes the table's state the first time, finds it again at every later render,
and returns the handle that `DataTable`, `DataTableFilter` and
`DataTableColumnsMenu` draw from. Call it in the component that draws them,
before you draw them, as `catalog.inc` below does.

This is where the rows are filtered and sorted, and only when something they
depend on changed: the query, a sort, a function, `version` or `count`. A
render caused by a hover, a scroll or a new selection reuses the rows it has,
and allocates nothing.

Leave out the last parameter, `site`, a `Site`: its default, `Site()`, records
the place of your call, its file, line and column. It tells this call's state
apart from another `use_data_table` in the same component, so two tables side
by side each keep their own sorts and selection, and a debug build names that
place in its messages, such as the one about the empty query under
`DataTableOptions`.

```cpp
inline Node* DataTable(const DataTableProps& p);
```

Draws the table: a header row, the rows in view, and the box around them,
with a message when no row is left and placeholder bars while `loading` is
true. Draw it in the component that called `use_data_table`.

The header starts with a checkbox that selects every row, or clears them all
when every row is selected. It shows a dash while only some rows are. Each
sortable header shows a two-way arrow: a click sorts by that column alone,
ascending, and the arrow points up; a second click sorts descending, and a
third leaves the rows unsorted. Shift+click adds the column as the next sort
level, and each sorted header then shows its level, 1 or 2, in small digits.
Each sortable header is also a stop for the Tab key, where Enter or Space
sorts as a click does, and Shift+Enter as a Shift+click does.

Rows select as in a list. A click selects one row, Ctrl+click adds or removes
one, and Shift+click selects every row from the last one clicked. A click on a
row's checkbox adds or removes that row alone. Once the table has the focus,
Up and Down select the row above or below, PageUp and PageDown select a row a
page away, Home and End select the first or the last row, Shift with any of
them extends the selection, and Ctrl+A selects every row. With Ctrl, those
keys move only a keyboard cursor, and leave the selection as it is; Space then
selects the cursor's row, and Ctrl+Space adds or removes it. The table draws
no mark on the cursor's row, so after Ctrl+Down a person sees where the cursor
went only once Space selects it. Drag the end edge of a header to make its
column wider or narrower.

A screen reader hears a grid while rows can be selected, and a table
otherwise.

```cpp
inline Node* DataTableFilter(DataTableHandle table, const DataTableFilterProps& p);
```

A text field whose text filters the rows: each letter typed calls the
handle's `set_query` with the new text, and the table runs your `filter` again
for every item. The field always shows the table's query, so
`table.set_query("Fern")` from your own code puts Fern in the field too. Put it
above the table, next to the columns menu, as `catalog.inc` below does.

```cpp
template<typename... C> Node* DataTableColumnsMenu(DataTableHandle table, const DataTableColumnsMenuProps& p, C&&... extra);
```

A button, labeled Columns, that opens a menu with a checkbox for each column
whose `hideable` is true, checked while the column shows. Uncheck Light in
`catalog.inc` below, and the Light column goes at once; check it again, and it
comes back at its old width. The menu lines up with the end edge of the
button.

Menu items that you pass after the props come at the end of the menu, after
the checkboxes: `DataTableColumnsMenu(table, {}, DropdownMenuSeparator({}))`
adds a line under them. The data table of the
[gallery](../../../guide/gallery.md#long-lists-and-tables) adds a separator
and a Clear selection item that way.

Example (`catalog.inc`):

```cpp
#include "ui/components/data_table.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

struct Plant {
  Str name;
  Str light;
  u32 cents;
};

constexpr Plant kPlants[] = {{"Fern", "Shade", 1250}, {"Cactus", "Sun", 800}, {"Basil", "Sun", 350},
                             {"Ivy", "Shade", 975}, {"Mint", "Part sun", 300}};

constexpr DataTableColumn kColumns[] = {
    {.title = "Plant", .sortable = true, .hideable = false},
    {.title = "Light", .width = 140, .sortable = true},
    {.title = "Price", .width = 120, .sortable = true, .align_end = true},
};

// The first 8 letters of a word as one number: the numbers sort as the words do.
u64 letters(Str s) {
  u64 key = 0;
  for (usize i = 0; i < 8; i++) key = key << 8 | (i < s.len() ? (u8)s[i] : 0);
  return key;
}

Node* example() {
  DataTableHandle table = use_data_table({
      .columns = {kColumns, IW_COUNT(kColumns)},
      .count = IW_COUNT(kPlants),
      .sort_key = [](u32 item, u32 column) -> u64 {
        const Plant& p = kPlants[item];
        return column == 0 ? letters(p.name) : column == 1 ? letters(p.light) : p.cents;
      },
      .filter = [](u32 item, Str query) { return find(kPlants[item].name, query) >= 0; }});
  return div("flex w-[480px] flex-col gap-4",
                div("flex items-center gap-2", DataTableFilter(table, {.placeholder = "Filter plants..."}),
                       DataTableColumnsMenu(table, {})),
                DataTable({.table = table,
                               .cell = [](u32 item, u32 column) {
                                 const Plant& p = kPlants[item];
                                 if (column == 0) return txt("", p.name);
                                 if (column == 1) return txt("", p.light);
                                 return txt("", fmt("$%u.%02u", p.cents / 100, p.cents % 100));
                               },
                               .label = [](u32 item) { return kPlants[item].name; },
                               .classes = "h-[228px] rounded-md border",
                               .aria_label = "Plants"}));
}
```

A table of five plants with all three parts, the filter field, the columns
menu and the table, in a column 480 px wide.

`Plant` is one record, and `kPlants` holds five of them. `kColumns` holds the
three columns. All three are `constexpr` outside any function, so they last as
long as the program, as the table needs: it keeps the address of `kColumns`,
not a copy. Plant can never be hidden (`.hideable = false`), so the columns
menu lists only Light and Price. Price is aligned to the end, for its digits.

`letters` turns a word into one number for sorting. It puts the first 8 letters
side by side in the 8 bytes of a `u64`, the first letter in the highest byte,
and fills the bytes past the end of a shorter word with zeros. Numbers made
this way sort as the words do: Basil gets a smaller number than Cactus. They
follow the letters' codes, so capitals come before small letters, Z before a,
and words that share their first 8 letters tie and keep item order.

`use_data_table({...})` makes the table's state and returns its handle,
`table`. The `sort_key` function gives the plant's name for column 0 and its
light for column 1, both through `letters`, and its price in cents for column 2.
The filter keeps a plant when `find` locates the query in its name. `find`
returns where the query starts in the text, or -1 when the text does not hold
it, and 0 for an empty query, so every plant shows while the field is empty.
It matches capitals exactly: fern finds nothing, and Fern finds Fern.

`div` builds a plain box, with its classes first and its children after
them: here a column (`flex-col`) with 16 px (`gap-4`) between the bar and the
table, and a bar (`flex items-center gap-2`) that holds `DataTableFilter`,
with its own hint, and `DataTableColumnsMenu`, with the default words.

`DataTable` draws the table from the same handle. The `cell` function draws
one cell, and `fmt` formats text the way `printf` does, so 1250 cents shows
as $12.50. `.label` lets a person click a row and type B to reach Basil.
`.classes` makes the box 228 px tall, the 41 px header and 5 rows of 37 px
with the 2 px of the border, and gives it a rounded border.

```cpp
struct DataTableHandle {
  StateHandle<Selection> selection;
  u32 rows() const;
  u32 item(u32 row) const;
  Str query() const;
  void set_query(Str q) const;
  Slice<const TableSort> sorts() const;
  void set_sorts(Slice<const TableSort> levels) const;
  void sort(u32 column, bool add = false) const;
  bool visible(u32 column) const;
  void set_visible(u32 column, bool show) const;
  f32 width(u32 column) const;
  u64 selected() const;
  void clear_selection() const;
};
```

What `use_data_table` returns: a small value that reads and changes the
table's state. Copy it freely, and capture it by value in a lambda, as
`[table] { table.clear_selection(); }` in `selection.inc` below does: every
copy works on the same table. Each change draws the component that called
`use_data_table` again.

| Function | What it does |
|---|---|
| `rows()` | How many rows show now, after the filter |
| `item(row)` | The item that a row shows. A row past the last gives `kNoIndex`, the largest `u32`, which names no item |
| `query()` | The filter text |
| `set_query(text)` | Sets the filter text, as typing in `DataTableFilter` does. The same text again changes nothing |
| `sorts()` | The sort levels, the first one deciding first. Their columns count in your array of columns |
| `set_sorts(levels)` | Replaces the sort levels. It skips levels whose direction is `None`, columns past the end of your array and a column given twice, and keeps the first 8 |
| `sort(column, add)` | Does what a click on the column's header does, or a Shift+click when `add` is true |
| `visible(column)` | Whether the column shows |
| `set_visible(column, show)` | Shows or hides the column, also one whose `hideable` is false |
| `width(column)` | The column's width in px, after any drag. 0 for a column past the end of your array |
| `selected()` | How many rows are selected |
| `clear_selection()` | Unselects every row |

`sort` and `set_sorts` take any column, also one whose `sortable` is false:
`sortable` only decides whether a person can click the header. So
`table.sort(2)` sorts `catalog.inc` by price from your code, as long as a
`sort_key` or a `compare` is given.

`selection` is the selection itself: the selected rows, not items.
`table.selection.get().contains(4)` tells whether row 4 is selected, and
`table.selection.get().first()` gives the lowest selected row, or `kNoIndex`.
Pass a row to `item` to reach your record:
`table.item(table.selection.get().first())`.

Example (`selection.inc`):

```cpp
#include "ui/components/data_table.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

constexpr Str kCities[] = {"Lisbon", "Nairobi", "Osaka", "Quito", "Tromso"};
constexpr DataTableColumn kColumns[] = {{.title = "City"}};

Node* example() {
  DataTableHandle table = use_data_table({.columns = {kColumns, 1}, .count = IW_COUNT(kCities)});
  return div("flex w-72 flex-col gap-2",
                DataTable({.table = table,
                               .cell = [](u32 item, u32) { return txt("", kCities[item]); },
                               .classes = "h-[228px] rounded-md border",
                               .aria_label = "Cities"}),
                div("flex items-center justify-between text-sm text-muted-foreground",
                       fmt("%llu of %u selected", (unsigned long long)table.selected(), table.rows()),
                       Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm,
                                   .disabled = table.selected() == 0,
                                   .on_click = [table] { table.clear_selection(); }},
                              "Clear")));
}
```

A table of five cities with a line under it that counts the selected rows and
a button that clears them. The picture shows it after a right-click on Osaka:
a right-click selects a row as a click does, unless the row is selected
already, so that a menu opened by the right-click can act on the selection.
The header's checkbox shows a dash, because 1 row of the 5 is selected.

`kCities` holds the cities and `kColumns` the one column, City. The options
give no `sort_key`, no `filter` and no `key`, so the rows are the items in
their order, and row 2 is Osaka.

`fmt("%llu of %u selected", ...)` writes the count. `table.selected()` is a
`u64`, so it is cast to `unsigned long long` for `%llu`, and `table.rows()` is
a `u32`, written with `%u`. Every change to the selection draws this component
again, so the line stays right: Ctrl+click Lisbon as well, and it reads 2 of 5
selected.

`Button` draws the Clear button. `ButtonVariant::Outline` gives it a thin
border, `ButtonSize::Sm` makes it 34 px tall, and `.disabled` turns it off
while nothing is selected. Its `on_click` lambda captures the handle by value,
`[table]`, and calls `table.clear_selection()`.

```cpp
constexpr u32 kDataTableMaxColumns = 64;
```

The most columns a table can have: 64. A longer array of columns is a
mistake: a debug build stops at a failed check, so that you see it, and a
release build shows the first 64 columns and ignores the rest. The limit is 64
because the table keeps which columns are hidden in the 64 bits of one number.

```cpp
constexpr u32 kDataTableMaxSorts = 8;
```

The most sort levels a table keeps: 8. A Shift+click on a ninth column does
nothing, `set_sorts` keeps the first 8 levels it accepts, and
`DataTableOrder::build` uses only the first 8 levels that are not `None`.

Example (`limits.inc`):

```cpp
#include "ui/components/data_table.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

bool example(u32 columns, u32 sort_levels) {
  return columns <= kDataTableMaxColumns && sort_levels <= kDataTableMaxSorts;
}
```

Checks a planned table against both limits. `example(3, 2)`, for 3 columns
sorted by 2 levels, returns `true`, and `example(70, 1)` returns `false`,
because 70 columns are more than the 64 that `kDataTableMaxColumns` allows.
