#pragma once
// Markdown: CommonMark with the GitHub extensions (tables, task list items, strikethrough,
// extended autolinks) and two inkwell extensions (@mentions and ticket references), parsed into a
// tree of nodes in an arena.
//
// Parsing never fails: any byte string gives a tree. It runs in two passes, blocks line by line
// and then the inline content of each paragraph, heading and table cell, with no recursion and in
// time linear in the input, hostile input included (long delimiter runs, deep brackets, unclosed
// backticks and HTML comments). Nesting deeper than Options::max_nesting (block quotes and lists,
// emphasis and links) is kept as text. Every node holds its byte range in the input, and its
// payload points into the input unless decoding changed it (escapes, entities, joined lines), so
// the input must outlive the tree.
//
//   Arena arena{};
//   md::Doc* doc = md::parse("ping @remote-tooltip, see gh-291", arena);
//   for (md::Walk w{doc->root}; w.next();)
//     if (w.entering && w.node->kind == md::Kind::Mention) log_info("%.*s", (int)w.node->text.len, w.node->text.ptr);
//   String out;
//   md::dump(doc, &out);  // (document (paragraph (text "ping ") (mention "remote-tooltip") ...
//
// Character references cover every HTML named reference (2,125 names, some decoding to two code
// points: "&ngE;" is U+2267 U+0338); unknown names such as "&notanentity;" stay text. Link labels
// match after full Unicode case folding (Unicode 18.0, without the Turkic folds) with whitespace
// runs collapsed, so a label of U+1E9E (capital sharp s) matches "[SS]". Unicode punctuation and
// symbols for emphasis flanking follow Unicode 18.0 too. Raw HTML is kept in the tree as written;
// to_html filters the disallowed raw HTML tags of GitHub's spec for documents parsed with
// Options::gfm.
#include "base/base.h"

namespace iw::md {

enum class Kind : u8 {
  // Blocks
  Document,
  BlockQuote,
  List,           // level: '-', '+' or '*' for bullets, '.' or ')' for ordered lists; number: start
  Item,           // flags: Task, Checked
  Paragraph,
  Heading,        // level: 1..6
  ThematicBreak,
  CodeBlock,      // text: the code (lines joined with '\n'), extra: info string, number: line count
  HtmlBlock,      // text: the raw lines
  Table,          // number: column count; children are rows, the first is the header
  TableRow,       // flags: Header; up to Table::number cells, fewer when the row is short (renderers pad)
  TableCell,      // level: Align
  // Inlines
  Text,           // text
  SoftBreak,
  HardBreak,
  Code,           // text: the code span content
  Emph,
  Strong,
  Strikethrough,
  Link,           // text: destination, extra: title, flags: Autolink, Email
  Image,          // text: source, extra: title; children are the description
  HtmlInline,     // text: the raw tag, comment or declaration
  Mention,        // text: the name without '@'
  TicketRef,      // text: the reference ("gh-291", "#55"), extra: prefix ("gh", "" for '#'), number
};

enum class Align : u8 { None, Left, Center, Right };

// Node::flags bits.
enum : u16 {
  kTight = 1 << 0,      // List: no blank lines between items or their blocks
  kOrdered = 1 << 1,    // List
  kTask = 1 << 2,       // Item: starts with [ ] or [x]
  kChecked = 1 << 3,    // Item: [x]
  kFenced = 1 << 4,     // CodeBlock
  kSetext = 1 << 5,     // Heading: underlined with = or -
  kHeader = 1 << 6,     // TableRow
  kAutolink = 1 << 7,   // Link: <url>, <email> or a bare www., http(s)://, ftp:// or email address
  kEmail = 1 << 8,      // Link autolink to an email address (text starts with "mailto:")
  kHashRef = 1 << 9,    // TicketRef: #123
};

// 88 bytes, allocated in the parse arena. Children form a doubly linked list.
struct Node {
  Kind kind = Kind::Document;
  u8 level = 0;
  u16 flags = 0;
  u32 number = 0;
  u32 start = 0;  // byte range in the input: [start, end)
  u32 end = 0;
  Node* parent = nullptr;
  Node* first_child = nullptr;
  Node* last_child = nullptr;
  Node* prev = nullptr;
  Node* next = nullptr;
  Str text;
  Str extra;

  bool has(u16 flag) const { return (flags & flag) != 0; }
};

struct Doc {
  Node* root = nullptr;
  Str src;
  u32 nodes = 0;  // in the tree, the root included
  u64 prefix_steps = 0;  // work counter: steps spent matching ticket_prefixes (tests budget it)
  bool gfm = false;      // parsed with Options::gfm, so to_html filters the disallowed raw HTML tags
};

// Ticket reference prefixes recognized by default ("gh-291").
inline constexpr Str kDefaultTicketPrefixes[] = {"gh"};

struct Options {
  u32 max_nesting = 32;     // deepest block quote / list nesting, and emphasis / link nesting
  bool gfm = true;          // tables, task list items, strikethrough, extended autolinks, raw HTML filter
  bool mentions = true;     // @name
  bool ticket_refs = true;  // prefix-123 for the prefixes below, and #123
  // The prefixes of prefix-123 references, matched exactly: a lowercase letter, then lowercase
  // letters, digits and '-' (other prefixes never match). With {"gh", "orchestrator"},
  // "gh-291" and "orchestrator-2" are references while "utf-8" and "sha-256" stay text; the
  // longest listed prefix wins, so with {"team", "team-2"} "team-2-17" is team-2 number 17. A
  // caller passing its own list includes "gh" if it wants it.
  Slice<const Str> ticket_prefixes{kDefaultTicketPrefixes, 1};
};

// Parses src (UTF-8; inputs of 4 GiB or more are cut) into a tree allocated in arena.
Doc* parse(Str src, Arena& arena, const Options& options = {});

// The first word of a code block's info string ("rust" for "rust title=main.rs").
Str code_language(const Node* code_block);
const char* kind_name(Kind k);

// Pre-order walk without recursion: every node is entered, then its children are walked, then it
// is exited (leaves too, right after entering).
//   for (md::Walk w{doc->root}; w.next();) if (w.entering) ...
struct Walk {
  const Node* root = nullptr;
  const Node* node = nullptr;
  bool entering = false;
  bool next();
};

struct DumpOptions {
  bool ranges = false;  // append @start-end to every node
};

// Appends the tree as an indented S-expression, one node per line:
//   (document
//     (heading 1
//       (text "Title")))
void dump(const Doc* doc, String* out, const DumpOptions& options = {});

struct HtmlOptions {
  // The most bytes to_html may append. Short table rows render their missing cells, so a few
  // kilobytes of input can ask for megabytes of HTML (2,000 columns and 2,000 one-cell rows: 12 KB
  // in, about 40 MB out): pass a budget when the input is untrusted.
  u32 max_bytes = 0xFFFFFFFEu;
  u64* work = nullptr;  // if set, receives the bytes measured and written (tests budget it)
};

// Appends HTML in the CommonMark reference style (raw HTML passes through, except that a gfm
// document writes "&lt;" for the '<' of title, textarea, style, xmp, iframe, noembed, noframes,
// script and plaintext tags; task items start with a disabled checkbox input; mentions and ticket
// references render as spans). For tests and previews. It measures the HTML first, stopping as
// soon as the measure passes the budget (so the work is bounded by the budget and the tree), then
// grows out once and writes it. Returns false, with out unchanged and nothing allocated, when the
// HTML is longer than options.max_bytes or would not fit in a String.
//   String html;
//   if (!md::to_html(doc, &html, {.max_bytes = 1 << 20})) show_error("the preview is too large");
[[nodiscard]] bool to_html(const Doc* doc, String* out, const HtmlOptions& options = {});

}  // namespace iw::md
