# `ui/components/command.h`

A command palette is a search field over a list of actions. You type a few
letters, the list keeps the rows whose names contain them, and the Up and Down
arrow keys and Enter run one, so a person reaches any action of your app
without the mouse. This header has two of them: `Command` puts the palette in
your page, and `CommandDialog` puts it in a dialog that opens from a button.

Call both yourself, with no `component` around them. During your render they copy
your rows and their words into memory that lasts until the next render, so
the rows can live in a local array. Then they start a component of their own,
which keeps what is typed and which row is highlighted.

```cpp
struct CommandItem {
  Str label, group;
  Str shortcut;
  bool disabled = false;
};
```

One row of the list. Name the fields you set, as in
`{.label = "Archive", .group = "Files", .disabled = true}`, or give them in
order, as in `{"Open file", "Files", "Ctrl+O"}`:

| Field | What it does | Default |
|---|---|---|
| `label` | The words of the row, and the only words the search reads. A row with no label has no name for a screen reader, and a debug build logs a warning about it | none |
| `group` | The name of the row's section, shown above it in small gray letters. Rows next to each other with the same group form one section: Files, Files, View, Files makes three sections, the last one a second Files | none: the section has no heading |
| `shortcut` | Words at the end of the row, in small gray letters, such as `"Ctrl+O"`. They are only a hint: the search ignores them, and the palette does not listen for those keys | none |
| `disabled` | Shows the row at half strength. The arrow keys skip it, a click on it does nothing, and `on_select` never receives it | `false` |

Example (`palette.inc`):

```cpp
#include "ui/components/command.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

static constexpr CommandItem kActions[] = {
    {"Open file", "Files", "Ctrl+O"},
    {"Save", "Files", "Ctrl+S"},
    {.label = "Archive", .group = "Files", .disabled = true},
    {"Zoom in", "View", "Ctrl+="},
    {"Zoom out", "View", "Ctrl+-"},
};

Node* example() {
  StateHandle<Str> last = use_state(Str("none yet"));
  return div("flex w-72 flex-col gap-2",
                Command({.items = {kActions, IW_COUNT(kActions)},
                             .placeholder = "Search actions",
                             .empty = "No matching actions",
                             .on_select = [last](u32 i) { last.set(kActions[i].label); }}),
                div("flex gap-1 text-sm",
                       txt("text-muted-foreground", "Last action:"),
                       txt("", last.get())));
}
```

A palette of five actions in two sections, with a line under it that shows
the last action chosen.

`kActions` holds the rows. It is `static constexpr`, so it lives as long as
the program: the function given to `on_select` reads it later, after the
render, when someone picks a row. Archive is disabled, so it shows faded and
cannot be chosen.

`use_state(Str("none yet"))` keeps one `Str` for the example, the label of
the last action, and `last.get()` reads it. `div` builds a plain box, with
its classes first and its children after them: here a column 288 px wide
(`w-72`), with 8 px (`gap-2`) between the palette and the line. `txt`
builds a line of words, with its classes first.

`Command({...})` builds the palette. `.items = {kActions, IW_COUNT(kActions)}`
gives it the array and the number of rows in it: `IW_COUNT` counts the
elements of an array, 5 here. `.on_select` receives the index of the chosen
row in `kActions` and stores its label with `last.set`, which draws the
example again: choose Save, and the line reads Last action: Save.

```cpp
enum class CommandRank : u8 {
  First, Second, Third, Hidden
};
```

What a rank function answers for one row. `First`, `Second` and `Third` show
the row: in each section, the `First` rows come first, then the `Second`
ones, then the `Third` ones, and rows with the same answer keep the order of
your array. `Hidden` hides the row. When every row of a section is hidden,
its heading hides too.

A number past `Hidden`, such as `(CommandRank)7`, hides the row as well, and
a debug build logs a warning that names the first such row.

```cpp
using CommandRanker = CommandRank (*)(Str label, Str query);
```

The type of a rank function: it takes a row's label and the query, both as
`Str`, and returns a `CommandRank`. It is a plain function pointer, so give
it a function, or a lambda that captures nothing, such as
`[](Str label, Str q) { return CommandRank::First; }`.

It runs only while the query has at least one letter; with an empty field,
every row shows in the order of your array. It runs once for each row every
time the query changes, and again when the rows or the function change, so
keep it fast and free of memory allocation. Do not keep the two strings: they
change after the call.

Example (`rank.inc`):

```cpp
#include "ui/components/command.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

// Initials first ("or" finds "Open recent"), then case-sensitive prefixes; the rest hide.
static CommandRank initials(Str label, Str q) {
  auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c + ('a' - 'A')) : c; };
  usize k = 0;
  for (usize i = 0; i < label.len() && k < q.len(); ++i)
    if ((i == 0 || label[i - 1] == ' ') && lower(label[i]) == lower(q[k])) ++k;
  if (k == q.len()) return CommandRank::First;
  return starts_with(label, q) ? CommandRank::Second : CommandRank::Hidden;
}

Node* example() {
  const CommandItem actions[] = {{"Open file", "Files"}, {"Open recent", "Files"}, {"Print", "Files"}};
  return Command({.items = {actions, IW_COUNT(actions)}, .rank = initials});
}
```

A palette that finds a row by the first letters of its words, the way some
editors do. `initials` is the rank function, and `.rank = initials` gives it
to `Command`.

`initials` goes over the label one letter at a time.
`i == 0 || label[i - 1] == ' '` is true at the first letter of each word,
and `k` counts the letters of the query found that way, in order. `lower`
turns `A` to `Z` into `a` to `z`, so `o` matches `O`. When all the letters are
found, the row is `First`. Else `starts_with(label, q)` asks whether the label
starts with the query, with capitals mattering, and such a row is `Second`.
Every other row is `Hidden`.

Type `or`, and only Open recent shows, as O and r start its two words. Type
`Op`, and Open file and Open recent show, both `Second`, in the order of the
array. Type `op`, and the palette shows No results, as the second test minds
capitals. The picture shows the palette before any typing, with every row in
the order of the array.

```cpp
struct CommandProps {
  Slice<const CommandItem> items;
  Str placeholder = "Search commands";
  Str empty = "No results";
  Fn<void(u32)> on_select;
  CommandRanker rank = nullptr;
  i32 selected = -1;
};
```

Everything about one palette. Name the fields you set, as in
`{.items = {kActions, IW_COUNT(kActions)}, .on_select = run}`:

| Field | What it does | Default |
|---|---|---|
| `items` | The rows, as the start of an array and the number of rows. `Command` copies them, words and all, so they can come from a local array or from words made during this render | none |
| `placeholder` | The gray words in the empty search field. They also name the field and the list for a screen reader. With `""` the field shows nothing, and the name stays Search commands | `"Search commands"` |
| `empty` | The words shown under the field when no row matches, 14 px, with 16 px of space above and below them | `"No results"` |
| `on_select` | Called when a row is chosen, with its index in `items`, not its place on the screen: Zoom in of `kActions` passes 3, whatever is typed | none: choosing a row does nothing |
| `rank` | A rank function, used while the query has at least one letter | `nullptr`: the search described under `Command` |
| `selected` | Source index of the currently selected item (`-1` for none). When valid and enabled, that row receives a trailing checkmark icon and `data-checked="true"`, and becomes the initial highlighted row on open (or when `selected` changes) while the query is empty | `-1` |

Example: `palette.inc`, above.

```cpp
struct CommandDialogProps {
  CommandProps command;
  Str trigger = "Open commands";
  Str title = "Commands";
};
```

Everything about one palette in a dialog. Name the fields you set, as in
`{.command = {.items = {kActions, IW_COUNT(kActions)}}, .trigger = "Find action"}`:

| Field | What it does | Default |
|---|---|---|
| `command` | The palette inside the dialog, with the fields of `CommandProps` | none |
| `trigger` | The words of the button that opens the dialog | `"Open commands"` |
| `title` | Visually hidden (`sr-only`) accessible name announced by a screen reader for the dialog | `"Commands"` |

Example (`dialog.inc`):

```cpp
#include "ui/components/command.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

static constexpr CommandItem kActions[] = {
    {"New window", "General", "Ctrl+N"},
    {"Settings", "General", "Ctrl+,"},
    {"Show sidebar", "View", "Ctrl+B"},
    {"Full screen", "View", "F11"},
};

Node* example() {
  StateHandle<Str> last = use_state(Str("none yet"));
  return div("flex items-center gap-4",
                CommandDialog({.command = {.items = {kActions, IW_COUNT(kActions)},
                                               .placeholder = "Search actions",
                                               .on_select = [last](u32 i) { last.set(kActions[i].label); }},
                                   .trigger = "Find action",
                                   .title = "Actions"}),
                div("flex gap-1 text-sm",
                       txt("text-muted-foreground", "Last action:"),
                       txt("", last.get())));
}
```

A button that opens a palette of four actions, with a line beside it that
shows the last action chosen, as in the first example. The picture shows the
dialog open, after a click on the button.

In the page, `CommandDialog` draws only a button with a thin border, Find
action. `.command` holds the props of the palette, as `Command` takes them,
and `.title` gives the dialog its visually hidden accessible name, Actions.
`div` puts the button and the line in a row, centered from top to bottom
(`items-center`), 16 px apart (`gap-4`).

Choose Settings, and the dialog closes first, then `on_select` runs and the
line reads Last action: Settings.

```cpp
inline constexpr struct CommandBuilder {
  Node* operator()(const CommandProps& p) const;
} Command{};
```

Builds a palette and returns its node. From top to bottom:

- A sharp-cornered box (`rounded-none`) with a 1 px border and drop shadow,
  using the popover surface: #FFFFFF on #FAFAFA in light mode, and #09090B in
  dark mode.
- The search header with a 16 px magnifying-glass icon and a 36 px tall
  borderless search field separated from the list by a 1 px bottom border.
- The list, at most 288 px tall: past that it scrolls. Each section starts
  with its group in 10 px uppercase semibold muted letters, and each row shows
  14 px text, its optional shortcut at the end in 12 px wide-tracked letters,
  and a trailing checkmark when its index matches `selected`.
- The highlighted row, filled with the theme's selection surface (#BED0F6
  with #09090B text in light mode, and #11224A with #FAFAFA text in dark
  mode).

The highlight starts on `selected` when it names an enabled item in `items`,
else on the first row that is not disabled. Typing a letter
filters the list at once, and moves the highlight to the first row left that
is not disabled. A row stays when its label contains the query, and capitals
do not matter for the letters `A` to `Z`: `open` finds Open file. Other
letters must match exactly, so a small accented letter does not find its
capital. In each section, a label equal to the query comes first, then the
labels that start with it, then the ones that contain it further in, and rows
that tie keep the order of your array. With the rows of `palette.inc`, typing
`a` hides View, puts Archive, which starts with a, above Save, which only
contains one, and highlights Save, since Archive is disabled.

The keys, while the search field has the focus:

- Down moves the highlight to the next row that is not disabled, and from the
  last one back to the first. Up does the opposite.
- Home and End go to the first and the last row that is not disabled,
  instead of moving the text cursor.
- Enter chooses the highlighted row and calls `on_select`. With no row
  highlighted, as when nothing matches, Enter does nothing.
- With Ctrl, Shift or Alt held down, none of these keys act on the list.

When the highlight goes to a row outside the visible part of the list, the
list scrolls to show it. A click on a row chooses it, and the focus stays in
the search field. Moving the pointer over the rows does not move the
highlight.

A screen reader hears the field as a combo box named after the placeholder,
and each row as an option of its list, with the highlighted row as the
current one, while the focus stays in the field.

If your rows change while the palette shows, say a new file joins Files, the
highlight stays on its row, found again by its label and group, when that row
still shows and is not disabled. Else it goes to the first row that is not
disabled.

Example: `palette.inc`, above.

```cpp
inline constexpr struct CommandDialogBuilder {
  Node* operator()(const CommandDialogProps& p) const;
} CommandDialog{};
```

Builds a button with a thin border, labeled with `trigger`, and the dialog it
opens, and returns its node. The dialog appears in the middle of the window,
over the page, which darkens under a black layer at 40% strength (`bg-black/40`).
Its sharp-cornered box (`rounded-none`) is at most 512 px wide (`max-w-lg`),
or 32 px narrower than the window when the window is narrower, and clips its
contents with no inner padding or gap (`overflow-hidden p-0 gap-0`) so the
palette fills the box edge to edge. `title` is rendered as a visually hidden
(`sr-only`) `DialogTitle` that names the dialog for screen readers without
taking visible space.

The dialog has no close button. Escape closes it, and so do a click outside
it and a choice of a row. A choice closes the dialog first, then calls
`on_select`.

When the dialog opens, the keyboard focus moves to the search field. Tab and
Shift+Tab cannot take it out of the dialog, and when the dialog closes it
goes back to the button. Each opening starts with an empty search, highlighting
`command.selected` when it names an enabled item and falling back to the first
row that is not disabled. A screen reader also hears a description of the
dialog that the screen does not show: Type to filter and use the arrow keys
to choose.

While someone types with an input method, as for Japanese, an Escape pressed
before the word is finished leaves the dialog open.

Example: `dialog.inc`, above.
