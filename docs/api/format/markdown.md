# `format/markdown.h`

Linear-time CommonMark parser with GFM extensions, `@mentions`, ticket references, S-expression dumping, and budgeted HTML rendering.

`format/markdown.h` (namespace `iw::md`) parses any UTF-8 byte string into an `Arena`-allocated doubly linked AST without failing and without call-stack recursion. Parsing runs in two passes (blocks line by line, then inlines once every link reference definition is collected) in linear worst-case time even on adversarial delimiter runs, deep brackets, or wide tables. Nesting deeper than `Options::max_nesting` stays literal text. Character references support all 2,125 HTML named entities (including two-code-point expansions such as `&ngE;`) plus numeric references, and link reference labels and emphasis flanking follow Unicode 18.0 case folding and punctuation tables. Every `Node` stores `[start, end)` byte offsets into `src`, and its `text` and `extra` payloads borrow into `src` unless decoding or line joining required an arena copy, so `src` must outlive the parsed `Doc`.

Public signatures share `u8`, `u16`, `u32`, and `u64` (`base/core.h`), `Arena` (`base/memory.h`), `Slice` (`base/array.h`), and `Str` and `String` (`base/str.h`). Examples also call `log_info` (`base/base.h`).

```cpp
enum class Kind : u8 {
  Document, BlockQuote, List, Item, Paragraph, Heading, ThematicBreak, CodeBlock, HtmlBlock, Table, TableRow, TableCell, Text, SoftBreak, HardBreak, Code, Emph, Strong, Strikethrough, Link, Image, HtmlInline, Mention, TicketRef
};
```

24-value `enum class Kind : u8` identifying every block and inline AST node kind. Block kinds are `Document`, `BlockQuote`, `List` (`level` holds `'-'`, `'+'`, `'*'`, `'.'`, or `')'`; `number` holds ordered start index), `Item` (`kTask`/`kChecked`), `Paragraph`, `Heading` (`level` `1..6`, `kSetext`), `ThematicBreak`, `CodeBlock` (`text` joined with `'\n'`, `extra` holds info string, `number` holds line count, `kFenced`), `HtmlBlock`, `Table` (`number` holds column count; first child is header row), `TableRow` (`kHeader`; may hold fewer cells than `Table::number`), and `TableCell` (`level` holds `(u8)Align`). Inline kinds are `Text`, `SoftBreak`, `HardBreak`, `Code`, `Emph`, `Strong`, `Strikethrough`, `Link` (`text` destination, `extra` title, `kAutolink`/`kEmail`), `Image` (`text` source, `extra` title, children hold alt description), `HtmlInline`, `Mention` (`text` without `'@'`), and `TicketRef` (`text` full ref such as `"gh-291"` or `"#55"`, `extra` prefix or `""`, `number` parsed integer).

```cpp
struct Node {
  Kind kind = Kind::Document;
  u8 level = 0;
  u16 flags = 0;
  u32 number = 0;
  u32 start = 0;
  u32 end = 0;
  Node* parent = nullptr;
  Node* first_child = nullptr;
  Node* last_child = nullptr;
  Node* prev = nullptr;
  Node* next = nullptr;
  Str text;
  Str extra;
  bool has(u16 flag) const;
};
```

88-byte AST node allocated inside the parse `Arena` with no destructor. Holds `kind`, `level`, `flags` (bitmask of `kTight`..`kHashRef`), `number`, byte range `[start, end)` in `Doc::src`, intrusive doubly linked tree pointers (`parent`, `first_child`, `last_child`, `prev`, `next`), and `Str` payloads `text` and `extra`. `has(u16 flag)` tests `(flags & flag) != 0`.

```cpp
struct Walk {
  const Node* root = nullptr;
  const Node* node = nullptr;
  bool entering = false;
  bool next();
};
```

Non-recursive pre-order tree cursor (`const Node* root = nullptr`, `const Node* node = nullptr`, `bool entering = false`). Each call to `next()` advances one step: every node is yielded first with `entering == true`, then its children in order, then again with `entering == false` (leaf nodes yield exit immediately after entry). Returns `false` after exiting `root` or immediately when `root == nullptr`.

```cpp
enum class Align : u8 {
  None, Left, Center, Right
};
```

Column alignment `enum class Align : u8` (`None`, `Left`, `Center`, `Right`) stored cast to `u8` in `TableCell::level` for both header cells (`<th>`) and body cells (`<td>`) parsed from GFM table separator rows.

```cpp
Str code_language(const Node* code_block);
```

Extracts the leading whitespace-delimited language word from a `Kind::CodeBlock` node's info string `code_block->extra` (for example returning `"rust"` for `"rust title=main.rs"`, or an empty `Str` when `extra` is empty). Callers must pass a non-null `Node*` because `code_language` reads `code_block->extra` directly.

```cpp
const char* kind_name(Kind k);
```

Returns a static lowercase snake_case C string name for `Kind` (`"document"`, `"block_quote"`, `"code_block"`, `"table_cell"`, `"ticket_ref"`, and so on, or `"?"` for an unrecognized enumerator). Used by `dump` and diagnostic logging.

Example (`walk.inc`):

```cpp
#include "format/markdown.h"

using namespace iw;

void example(const md::Doc& doc) {
  for (md::Walk walk{doc.root}; walk.next();) {
    if (!walk.entering) continue;
    const md::Node* node = walk.node;
    if (node->kind == md::Kind::CodeBlock) {
      Str lang = md::code_language(node);
      log_info("%s: %.*s", md::kind_name(node->kind), (int)lang.len(), lang.ptr);
    }
    if (node->kind == md::Kind::TableCell && node->level == (u8)md::Align::Right) log_info("Right-aligned cell");
  }
}
```

Walks `doc.root` iteratively with `md::Walk`, skipping exit events (`!walk.entering`), extracts the code language of every `Kind::CodeBlock` via `md::code_language` and `md::kind_name`, and checks `Kind::TableCell` nodes for `(u8)md::Align::Right` alignment before logging via `log_info`.

```cpp
struct Doc {
  Node* root = nullptr;
  Str src;
  u32 nodes = 0;
  u64 prefix_steps = 0;
  bool gfm = false;
};
```

Arena-allocated document returned by `parse`: `Node* root` (always a `Kind::Document` node), `Str src` (view of the parsed input, truncated to `0xFFFFFFFE` bytes if `>= 4 GiB`), `u32 nodes` (total nodes in the tree including `root`), `u64 prefix_steps` (trie step counter spent matching `ticket_prefixes`, used to verify linear performance budgets), and `bool gfm` (records whether `Options::gfm` was active so `to_html` applies raw HTML tag filtering).

```cpp
struct Options {
  u32 max_nesting = 32;
  bool gfm = true;
  bool mentions = true;
  bool ticket_refs = true;
  Slice<const Str> ticket_prefixes{kDefaultTicketPrefixes, 1};
};
```

Configuration struct passed to `parse`: `u32 max_nesting = 32` (maximum block-quote/list depth and emphasis/link depth; deeper nesting stays text), `bool gfm = true` (enables tables, task items, strikethrough, extended autolinks, and GFM disallowed raw HTML filtering in `to_html`), `bool mentions = true` (recognizes `@name` starting with an alphanumeric byte followed by alphanumerics, `'_'`, `'.'`, or `'-'`, trimming trailing `'.'` and `'-'`), `bool ticket_refs = true` (recognizes `#123` and `<prefix>-123`), and `Slice<const Str> ticket_prefixes` (defaults to `kDefaultTicketPrefixes`, `{"gh"}`). Valid prefixes begin with a lowercase ASCII letter followed by lowercase ASCII letters, digits, or `'-'` (other entries are skipped); longest listed prefix wins, and custom slices replace `"gh"` unless included explicitly.

```cpp
Doc* parse(Str src, Arena& arena, const Options& options = {});
```

Parses UTF-8 `src` into an `Arena`-allocated `Doc*` using two iterative passes (block structure then inline delimiters, links, mentions, ticket refs, and extended autolinks). Never returns null and never fails; treats null `src.ptr` as empty and truncates inputs of 4 GiB or more to `0xFFFFFFFE` bytes. All internal parser scratch arrays live outside `arena` and are freed before `parse` returns.

```cpp
struct DumpOptions {
  bool ranges = false;
};
```

Formatting options passed to `dump`: `bool ranges = false` (when `true`, appends ` @start-end` byte offsets from `Node::start` and `Node::end` after each node's fields in the S-expression output so tests and tooling can verify exact source spans).

```cpp
void dump(const Doc* doc, String* out, const DumpOptions& options = {});
```

Appends an indented S-expression representation of `doc` to `*out` (without clearing existing bytes in `*out`), printing one node per line with two spaces per nesting depth, node kind from `kind_name`, relevant attributes (`tight`/`loose`, `[x]`/`[ ]`, `info=...`, `title=...`, `autolink`, `header`, alignment), escaped string payloads (`\"`, `\\`, `\n`, `\t`, `\xHH`), and optional `@start-end` ranges.

Example (`outline.inc`):

```cpp
#include "format/markdown.h"

using namespace iw;

void example(Str input, Arena& arena, String* outline) {
  const md::Doc* doc = md::parse(input, arena, {.mentions = false, .ticket_refs = false});
  md::dump(doc, outline, {.ranges = true});
}
```

Parses `input` into `arena` with `@mentions` and ticket references disabled (`{.mentions = false, .ticket_refs = false}`), then appends an indented S-expression outline including `@start-end` byte ranges to `outline` via `md::dump`.

```cpp
struct HtmlOptions {
  u32 max_bytes = 0xFFFFFFFEu;
  u64* work = nullptr;
};
```

Budget and telemetry options for `to_html`: `u32 max_bytes = 0xFFFFFFFEu` (maximum HTML bytes `to_html` may append; essential on untrusted input because short table rows pad missing columns and a small input can expand to tens of megabytes) and `u64* work = nullptr` (when non-null, accumulates total bytes measured during the pre-pass and written during the emit pass).

```cpp
[[nodiscard]] bool to_html(const Doc* doc, String* out, const HtmlOptions& options = {});
```

`[[nodiscard]]` CommonMark-style HTML serializer that appends HTML for `doc` to `*out`. Performs a zero-allocation linear measuring pass first (computing missing table cell padding in time proportional to the row's present cells without iterating missing columns and aborting immediately if output exceeds `min(options.max_bytes, 0xFFFFFFFE - out->len())`), then reserves exact capacity once and writes. Returns `false` with `*out` unchanged and nothing allocated on budget overflow. When `doc->gfm` is `true`, rewrites the `'<'` of disallowed raw HTML tags (`title`, `textarea`, `style`, `xmp`, `iframe`, `noembed`, `noframes`, `script`, `plaintext`, case-insensitive) to `"&lt;"`. Task items emit a disabled `<input type="checkbox">`, mentions emit `<span class="mention">`, and ticket refs emit `<span class="ticket">`.

Example (`preview.inc`):

```cpp
#include "format/markdown.h"

using namespace iw;

bool example(Arena& arena, String* output) {
  const md::Doc* doc = md::parse("## Reading list", arena);
  return md::to_html(doc, output, {.max_bytes = 4096});
}
```

Parses `"## Reading list"` into `arena` with default options and renders it to HTML into `output` under a `4096`-byte output budget via `md::to_html`, returning `false` if the rendered HTML exceeds `4096` bytes.

```cpp
enum : u16 { kTight = 1 << 0, kOrdered = 1 << 1, kTask = 1 << 2, kChecked = 1 << 3, kFenced = 1 << 4, kSetext = 1 << 5, kHeader = 1 << 6, kAutolink = 1 << 7, kEmail = 1 << 8, kHashRef = 1 << 9, };
```

Unscoped `enum : u16` defining the ten `Node::flags` bitmasks tested with `Node::has(flag)`: `kTight` (`1 << 0`, tight `List` with no blank lines between items or blocks), `kOrdered` (`1 << 1`, ordered `List`), `kTask` (`1 << 2`, task list `Item`), `kChecked` (`1 << 3`, checked `[x]` task `Item`), `kFenced` (`1 << 4`, fenced `CodeBlock`), `kSetext` (`1 << 5`, setext-underlined `Heading`), `kHeader` (`1 << 6`, header `TableRow`), `kAutolink` (`1 << 7`, angle-bracket or extended bare `Link`), `kEmail` (`1 << 8`, email autolink whose `text` starts with `"mailto:"`), and `kHashRef` (`1 << 9`, `#123` `TicketRef`).

Example (`task.inc`):

```cpp
#include "format/markdown.h"

using namespace iw;

bool example(const md::Node& node) {
  return node.kind == md::Kind::Item && node.has(md::kTask) && node.has(md::kChecked);
}
```

Inspects a `md::Node` to determine whether it represents a completed GFM task list item by checking `node.kind == md::Kind::Item && node.has(md::kTask) && node.has(md::kChecked)` against the flag bitmask constants.
