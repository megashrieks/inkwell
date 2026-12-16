# `ui/components/code_block.h`

A code block shows code the way an editor does: in letters that all have the
same width, with keywords, strings and comments each in a color of their own.
`CodeBlock` builds one. A header runs along its top, with the name of the file
and a button that copies the code. Give it several files and it shows one at a
time, with a tab for each file in the header.

`CodeBlock` keeps state of its own, such as which file it shows. Call it
directly as `CodeBlock({...})`: it mounts a component instance in the
tree that keeps that state from one render to the next.

The block does not copy your files: it points at them. The copy button, for
one, reads the text of the file when someone presses it, which may be minutes
after the render that made the props. So keep the files and their texts where
they last, and do not change them while the block shows them: in `static`
data, as the examples below do, in the state of your app, or in memory from
the render that builds the props. There, `str(text)` makes a copy of a
text, and `alloc<CodeFile>(2)` makes room for an array of 2 files, both
kept until that component renders again. Never point at an ordinary array
declared inside a function, such as `char text[64]`: it is gone when the
function returns, and the copy button would read whatever is there by then.

```cpp
struct CodeFile {
  Str filename;
  syntax::Lang language;
  Str source;
  Slice<const u32> highlighted;
};
```

One file of a code block: its name, its language and its text. Name the
fields you set, as in
`{.filename = "main.go", .language = syntax::Lang::Go, .source = "package main"}`:

| Field | What it does | Default |
|---|---|---|
| `filename` | The name the header shows while the file is on show, in 12 px gray letters of one width. If it does not fit, it ends in three dots | empty: no name |
| `language` | The language of the code, which picks its colors and names its tab | `syntax::Lang::Plain`: only signs get a color, and the tab says Text |
| `source` | The code. A line feed, `\n`, ends each line, so one at the very end adds an empty last line | empty: one empty line |
| `highlighted` | The numbers of the lines to mark, from 1, in increasing order | none |

The languages are the names in `syntax::Lang`, from `text/syntax.h`: `Plain`,
`TypeScript`, `Tsx`, `JavaScript`, `Jsx`, `Json`, `Css`, `Html`, `Xml`,
`Markdown`, `Python`, `Shell`, `C`, `Cpp`, `Rust`, `Go` and `Diff`. If you have
a file extension, `syntax::lang_from_name("py")` gives its language, here
`syntax::Lang::Python`, and `Plain` for one it does not know.

Give `highlighted` an array and its length: with
`static constexpr u32 kMarks[] = {3, 7};`, `.highlighted = {kMarks, 2}` marks
lines 3 and 7. A line can end in a carriage return and a line feed, `\r\n`, as
in text from Windows: the block leaves the `\r` out, so the line shows the
same.

```cpp
struct CodeBlockProps {
  Slice<const CodeFile> files;
  Str title;
  bool numbers = false;
  bool light_surface = false;
  bool operator==(const CodeBlockProps& o) const;
};
```

Everything about one code block. Name the fields you set, as in
`{.files = {kFiles, 2}, .title = "Tax"}`:

| Field | What it does | Default |
|---|---|---|
| `files` | The files: an array and how many of its files to show, as in `{kFiles, 2}`. With none, the block draws nothing | none |
| `title` | A name for the whole block, which the header shows before the file name, in 12 px letters a little bolder than plain text | none |
| `numbers` | `true` shows the number of each line at its left | `false` |
| `light_surface` | `true` keeps the code colors of light mode in dark mode too | `false` |

Leave `light_surface` at `false` on an ordinary page. In dark mode, the code
then gets pale colors, made to read on the dark background the block has
there. Set it to `true` only for a block that you keep light in dark mode,
such as a preview of a printed page on white. It changes the colors of the
code only: the background, border, header and plain words of the block still
take the theme colors `--code`, `--card`, `--border`, `--muted`, `--foreground`
and `--muted-foreground` of the page. So give those light values on a parent of
the block too, as in `->var("--code", "#FFFFFF")`.

Example (`type_CodeFile.inc`):

```cpp
#include "ui/components/code_block.h"

using namespace iw;
using namespace iw::ui;

Node* example() {
  static constexpr u32 kReturnLine[] = {3};
  static constexpr CodeFile kFiles[] = {
      {.filename = "price.cpp",
       .language = syntax::Lang::Cpp,
       .source = "// The price with 20% tax, in cents.\n"
                 "int with_tax(int cents) {\n"
                 "  return cents * 120 / 100;\n"
                 "}",
       .highlighted = {kReturnLine, 1}},
      {.filename = "price.py",
       .language = syntax::Lang::Python,
       .source = "# The price with 20% tax, in cents.\n"
                 "def with_tax(cents):\n"
                 "    return cents * 120 // 100",
       .highlighted = {kReturnLine, 1}},
  };
  return CodeBlock({.files = {kFiles, 2}, .title = "Tax", .numbers = true});
}
```

A block titled Tax that shows one function in two languages, C++ and Python,
with line numbers on. `kFiles` holds the two files, and `kReturnLine` the one
line to mark in each: line 3, where the function returns its price. Both
arrays are `static constexpr`: the compiler makes them once, they last as
long as the program, and they never change, which is what the block needs.

`{kFiles, 2}` gives the array and how many files in it to show.
`CodeBlock({...})` mounts the block as a component, so it keeps which
file it shows. It opens on the first file, price.cpp, and its header shows
that file name. The tabs are named C++ and Python, after the languages. Click
Python and the block shows price.py, with its own line 3 marked.

```cpp
// CodeBlockProps member
bool operator==(const CodeBlockProps& o) const;
```

Whether two props are the same, so that `CodeBlock` can skip drawing again
when its props did not change. It compares `files` by where the array is and
how many files it has, not by what the files say, which stays quick for a file
of any length. It compares `title` by its address and length, and `numbers`
and `light_surface` by their values.

So to show new code, pass a new array. Change a text inside the same array,
and `CodeBlock` sees the same props and keeps showing the old code.

Example (`CodeBlockProps_operator.inc`):

```cpp
#include "ui/components/code_block.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  static constexpr CodeFile kFiles[] = {
      {.filename = "hello.py", .language = syntax::Lang::Python, .source = "print(\"Hello\")"}};
  const CodeBlockProps a{.files = {kFiles, 1}, .title = "Greeting"};
  const CodeBlockProps b{.files = {kFiles, 1}, .title = "Greeting"};
  return a == b;
}
```

Two props with the same title and the same array, `kFiles`, so `a == b` is
`true`. A second array with the same file in it, at another address, would
make `a == b` `false`, even though both blocks would show the same line of
code: `print("Hello")`.

```cpp
template<typename... C> LibraryNode<code_detail::CodeBlock> CodeBlock(const CodeBlockProps& p, C&&... children);
```

Builds a code block and returns its node. Call it directly as
`CodeBlock({...})`, as the example `type_CodeFile.inc`, above, does. With
no files, it returns `nullptr` and draws nothing.

The block is as wide as the space around it, with a 1 px border and corners
rounded by 4 px. From the top, it has:

- A header 32 px tall, in a soft fill (`bg-muted`). It holds a small file
  icon, the title and the name of the file on show, and at its end the tabs,
  an Expand button for a long file, and the copy button.
- The code, in 13 px letters of one width, a line every 20 px. Lines do not
  wrap: when a line is wider than the block, the code scrolls sideways, and
  while some of it is hidden at the right, that edge fades out over 20 px.
  With `numbers`, the numbers stand in a gray column at the left, 8 px wide
  for each digit of the last number plus a 12 px gap. They stay out of a text
  you select, and a screen reader skips them.

The code is as tall as its lines, up to 480 px, which is 24 lines. A longer
file scrolls inside the block, and the header gets an Expand button. It lets
the code grow to 960 px, 48 lines, and then reads Collapse.

The colors come from the code theme of the library, `syntax::kCodeThemes`:
its light colors in light mode and its dark ones in dark mode. Signs such as
`{`, `;` and `=`, outside strings and comments, are gray in every language,
even in `Plain` text, where nothing else gets a color.

The copy button is a 24 px square at the end of the header. It copies the
text of the file on show, and for 2 seconds after, its icon becomes a check
mark and its name Copied, which a screen reader reads out. Point at it, or
reach it with Tab, and its name, Copy code, shows in a small label under it.
If the copy fails, the button stays as it was.

With two files or more, the header has a tab for each, named after its
language, as `syntax::lang_label` names it: C++, Python, Go. The tab on show
has a 2 px line under it, and the others are gray. Click a tab, or reach the
tabs with Tab and move with the Left and Right arrow keys, Home and End, and
the block shows that file at once. Left on the first tab goes round to the
last. In a right-to-left layout, Left and Right swap. Since the tabs say
languages, not file names, they suit one program in several languages: two
C++ files would get two tabs both named C++.

A marked line, from `highlighted`, gets a bar 2 px wide in the color of text
at its left edge, a faint shade behind it (that color at 4%), and its number
in that color instead of gray. A debug build checks the list. When a number
is not larger than the one before it, is 0, or is past the last line, it
writes a message to the log and marks no line.

Tab reaches the code itself too, after the buttons. The Up and Down arrow
keys then scroll it 40 px at a time, Left and Right 40 px sideways, Page Up
and Page Down by seven eighths of its height, and Home and End to its top
and its bottom. The code draws no ring while it has the focus, so nothing
shows when Tab reaches it.

The block builds rows only for the lines in view and 4 more above and below:
at most 32 rows, or 56 when expanded, however long the file is. It colors a
line when it first builds its row. When the text of a file changes, it finds
the part that changed and colors again only those lines and the lines after
them whose colors the change affects. Type `/*` on line 10 of a C++ file, and
the lines after it, up to the next `*/`, become a comment; change a word on
line 10, and only line 10 is colored again.

Example: `type_CodeFile.inc`, above.
