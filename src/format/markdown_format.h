#pragma once
// Markdown (port of inkwell-ts packages/format-markdown): a pluggable, zero-dependency engine.
//
// The engine owns only the generic machinery: splitting lines into blocks, paragraphs, text,
// escaping, character references, hard breaks and the fallbacks. Everything node or mark specific
// (headings, lists, emphasis, links, tables...) comes from the plugin that owns the node or mark, as
// a MarkdownContribution under kMarkdownKey (PluginSpec::extensions), so a schema gets exactly the
// syntax of the plugins it was built from.
//
// Writing: each block asks its type's writer for markdown; a missing writer, or one that declines
// (the node is not representable, like a table inside a table cell), falls back first to the node's
// HTML from the schema's toDOM rules, written as a CommonMark HTML block on one line (or an open
// tag line and a content line) followed by a blank line, with line breaks in text and attributes as
// character references. The HTML is kept only when it parses back (through the parseDOM rules) to
// the identical node; otherwise the fallback is a fenced block with the info string inkwell holding
// the node's JSON. Inline nodes, and text nodes with marks that have no syntax, likewise fall back
// to inline HTML (markdown punctuation in it written as character references) and then to
// <span data-inkwell="json">text</span> (the JSON then holds the text with those marks only; marks
// with syntax still wrap it). Every fallback is a Loss with fallback "html" or "json", and the
// parser restores the exact node from all three forms.
//
// Parsing: block rules are tried by priority at each line start; lines no rule claims form
// paragraphs. Raw HTML blocks (CommonMark kinds 1 to 7) and inline HTML elements whose end tag is
// in the same inline run are read with the HTML parser and the schema's parseDOM rules; inline HTML
// that does not read cleanly stays text. Inline rules are dispatched by trigger character. Rules get
// small parser objects with helpers (nested parsing, delimiter runs, link syntax, attribute blocks).
#include "format/format.h"

namespace iw::format {

struct MdWriter;
struct MdBlockParser;
struct MdInlineParser;

struct MdInlineOptions {
  Str hard_break;  // how hard breaks are written (default a backslash and newline; "<br>" in one-line contexts)
};

// Writes a node (block writers: its lines without a trailing newline; inline writers: the markup)
// to out. Returns false when this node cannot be represented: the engine writes the JSON fallback
// instead (and drops the losses the writer reported).
using MdNodeWriteFn = bool (*)(const model::Node* node, MdWriter& w, const model::Node* parent, i32 index, String& out);

struct MdNodeSyntax {
  Str type;
  MdNodeWriteFn write = nullptr;
};

struct MdMarkSyntax {
  Str type;
  Str open;  // delimiters, unless open_fn / close_fn write them
  Str close;
  void (*open_fn)(const model::Mark* mark, MdWriter& w, String& out) = nullptr;
  void (*close_fn)(const model::Mark* mark, MdWriter& w, String& out) = nullptr;
  i32 rank = 50;  // nesting among marks opened together: lower is outer (links 0)
  // Writes the marked text itself (code spans): no escaping, open and close are not used.
  void (*text)(Str text, const model::Mark* mark, MdWriter& w, String& out) = nullptr;
};

struct MdBlockRule {
  Str name;
  i32 priority = 0;  // higher runs first (the ```inkwell fallback runs before all)
  bool (*start)(Str line, MdBlockParser& p) = nullptr;  // cheap test: can the rule start at line?
  bool interrupts = true;                                // may interrupt a paragraph
  // Parses from p.pos, advancing it past the lines consumed, and appends the nodes to out. False
  // declines (p.pos is restored).
  bool (*parse)(MdBlockParser& p, Array<model::NodeRef>& out) = nullptr;
};

struct MdInlineRule {
  Str name;
  Str triggers;  // the characters the syntax can start with
  i32 priority = 0;
  // Parses at src[pos], adding nodes through p. Returns the index after the syntax, or -1 to decline.
  isize (*parse)(MdInlineParser& p, Str src, usize pos, const model::MarkSet* marks) = nullptr;
};

// A paragraph's text followed by line (setext underlines): the node they form, or null.
using MdUnderlineFn = model::NodeRef (*)(Str line, Str text, MdBlockParser& p);
// Bytes at text[i] that get a backslash in front so they do not read as syntax (0: none). user:
// the contribution's user data.
using MdEscapeFn = usize (*)(Str text, usize i, const void* user);
// Whether plain text looks like markdown worth converting (pasting).
using MdHintFn = bool (*)(Str text);

// What a plugin teaches the markdown format: PluginExtension{&kMarkdownKey, &contribution}. The
// contribution must outlive the plugin's configurations. Callbacks see its user data in
// MdWriter::user, MdBlockParser::user and MdInlineParser::user.
struct MarkdownContribution {
  Slice<const MdNodeSyntax> nodes;
  Slice<const MdMarkSyntax> marks;
  Slice<const MdBlockRule> blocks;
  Slice<const MdInlineRule> inlines;
  Slice<const MdUnderlineFn> underlines;
  MdEscapeFn escape = nullptr;
  Slice<const MdHintFn> hints;
  const void* user = nullptr;
};

extern const FormatKey kMarkdownKey;
extern const Format kMarkdownFormat;

// ---------------------------------------------------------------------------------------------
// Syntax helpers shared by rules

struct MdLink {
  Str text;      // the raw label between the brackets
  String href;   // unescaped
  bool has_title = false;
  String title;
  usize end = 0;  // index after the closing parenthesis
};

struct MdAttr {
  Str key;
  model::Value value;
};

struct MdAttrBlock {
  Array<MdAttr> attrs;
  Array<Str> classes;
  usize end = 0;  // index after the closing brace
  const MdAttr* find(Str key) const;
  bool has_class(Str cls) const;
};

// [text](href "title") with the [ at src[pos].
bool md_link(Str src, usize pos, MdLink* out);
// {.class key=value key="quoted"} with the { at src[pos].
bool md_attr_block(Str src, usize pos, MdAttrBlock* out);
bool md_blank(Str line);  // only spaces and tabs
u32 md_indent_of(Str line);  // columns of leading whitespace (tabs to 4)
Str md_dedent(Str line, u32 n);  // removes up to n columns of indentation
Str md_trim(Str s);  // spaces and tabs at both ends
// Backslash escapes of ASCII punctuation removed.
void md_unescape(Str text, String& out);
bool md_punct(char c);
// Whether some line of text passes test (multiline hints).
bool md_any_line(Str text, bool (*test)(Str line));
// Whether text has delim, then a non-space, then (on the same line) a non-space and delim again:
// "**bold**" for "**".
bool md_has_pair(Str text, Str delim);
// Percent encoding (encodeURIComponent) and decoding (false for malformed escapes or UTF-8).
void md_uri_encode(Str text, String& out);
bool md_uri_decode(Str text, String& out);

// ---------------------------------------------------------------------------------------------
// Writer API (for node and mark writers)

struct MdWriterImpl;

struct MdWriter {
  const model::Schema* schema = nullptr;
  const void* user = nullptr;  // the running contribution's user data
  // Handed from list writers to their item writers.
  String list_marker;
  bool list_tight = false;

  // A node's block children, separated by blank lines (single newlines when tight).
  void blocks(const model::Node* parent, String& out, bool tight = false);
  // One block child of parent, with the JSON fallback when it has no representation.
  void block(const model::Node* node, const model::Node* parent, i32 index, String& out);
  // A node's inline content.
  void inline_content(const model::Node* parent, String& out, const MdInlineOptions& options = {});
  // Plain text escaped so it reads back literally.
  void escape(Str text, String& out);
  // text with the first line prefixed by first and the other non-empty ones by rest.
  static void indent(Str text, Str first, Str rest, String& out);
  // A link destination (<...> when it has spaces, parentheses or brackets).
  static void url(Str href, String& out);
  // " \"title\"" for a link or image title (nothing for null or "").
  static void title(const model::Value& title, String& out);
  // {.cls key=value ...} for the values given (nothing when there are none).
  static void attrs(Slice<const MdAttr> values, Str cls, String& out);
  // Whether every attribute of node not in handled has its default.
  static bool defaults_except(const model::Node* node, Slice<const Str> handled);
  void loss(Str type, Str reason, Str fallback = Str());

  MdWriterImpl* impl = nullptr;
};

// ---------------------------------------------------------------------------------------------
// Parser APIs (for block and inline rules)

struct MdContext;

struct MdBlockParser {
  const model::Schema* schema = nullptr;
  const void* user = nullptr;  // the running rule's contribution user data
  Slice<const Str> lines;
  u32 pos = 0;
  MdContext* ctx = nullptr;

  // Parses a separate run of lines (the content of a container) into blocks.
  void parse_blocks(Slice<const Str> lines, Array<model::NodeRef>& out);
  void parse_inline(Str text, Array<model::NodeRef>& out, const model::MarkSet* marks = nullptr);
  // Whether a block that may interrupt a paragraph starts at line.
  bool interrupts(Str line);
  // A node of the type with the attributes (unknown names ignored, invalid values: the default),
  // filling or fitting the content; null when the type is missing or no valid node can be made.
  model::NodeRef make(Str type, Slice<const model::AttrInit> attrs = {}, Slice<const model::NodeRef> content = {});
  model::NodeRef make(const model::NodeType* type, Slice<const model::AttrInit> attrs = {},
                      Slice<const model::NodeRef> content = {});
  model::NodeRef paragraph(Slice<const model::NodeRef> content);
  // Text kept for the rest of the parse (lines built by a rule).
  Str keep(Str text);
  void loss(Str type, Str reason, Str fallback = Str());
};

struct MdInlineParser {
  const model::Schema* schema = nullptr;
  const void* user = nullptr;
  MdContext* ctx = nullptr;
  Array<model::NodeRef> out;

  void text(Str value, const model::MarkSet* marks);
  // Adds an inline node, adding marks to its own.
  void push(const model::Node* node, const model::MarkSet* marks);
  // Parses nested inline markdown.
  void parse(Str src, const model::MarkSet* marks);
  // Inline markdown read as plain text: escapes and references resolved, markup dropped.
  void plain(Str src, String& out);
  // marks plus a mark of the named type; false when the schema lacks it or the attrs are invalid.
  bool mark(Str name, Slice<const model::AttrInit> attrs, const model::MarkSet* marks, model::MarkSetRef* out);
  // Index of the closing delim for emphasis-like markup opened before from, or -1. Runs of the
  // delimiter character shorter than min_run are plain text.
  isize closer(Str src, usize from, Str delim, u32 min_run = 1);
  // Emphasis-like markup at pos: delim, content (parsed with inner), delim. The end index or -1.
  isize delimited(Str src, usize pos, Str delim, const model::MarkSet* inner, u32 min_run = 1);
  void loss(Str type, Str reason, Str fallback = Str());

  // Scan memos for the source being scanned (closer stays linear).
  Str memo_src;
  HashMap<u64, isize> skip_memo;
  HashMap<u64, usize> no_closer;
  // Open text run buffered until marks change, a non-text node is added, or outermost parse ends.
  String open_text;
  model::MarkSetRef open_marks;
  u32 parse_depth = 0;
  void flush_text();
  isize skip(Str src, usize i);
  isize html(Str src, usize i, const model::MarkSet* marks, Str plain);
  void hard_break(const model::MarkSet* marks);
};

// ---------------------------------------------------------------------------------------------
// Entry points beyond the codec

// Markdown for a fragment of block content (inline content is written as one paragraph).
Encoded markdown_from_fragment(const model::Configuration* config, const model::Fragment& fragment);
// Parses markdown into top-level content, or into an open slice (a pasted paragraph joins the one at
// the cursor).
model::Fragment markdown_to_fragment(const model::Configuration* config, Str markdown, LossLog* losses = nullptr);
model::DocSlice markdown_to_slice(const model::Configuration* config, Str markdown);
// Whether plain text looks like markdown worth converting.
bool looks_like_markdown(const model::Configuration* config, Str text);

// ---------------------------------------------------------------------------------------------
// Saving with the source bytes kept
//
// A file saved after an edit keeps the bytes of every top-level block the edit did not touch, so
// "Title\n=====\n\nsnake_case\n\nold" with old edited to new saves as "Title\n=====\n\nsnake_case\n\nnew",
// not as "# Title\n\nsnake\\_case\n\nnew".

// One top-level block of the source: the bytes [start, end) from its first line to the end of its
// last non-blank line (no line end), and the document children [first, first + count) it made.
// Lines that made no node (blank lines, HTML comments) lie in the gaps between blocks.
struct MdSourceBlock {
  u32 start = 0, end = 0;
  u32 first = 0, count = 0;
};

struct MdSource {
  // The document the blocks were read into. Holding it keeps every child alive, so no new node can
  // be made at a child's address: with a deleted block's paragraph freed, a paragraph typed later
  // could land at its address, and the save would write the deleted block's bytes for it.
  model::NodeRef doc;
  String text;                          // the bytes read (invalid UTF-8 scrubbed)
  Array<MdSourceBlock> blocks;          // in source order
  HashMap<const model::Node*, u32> at;  // each child of doc: its index
};

// decode() that also fills source. The source is left empty with a null doc when the document's
// children are not the parsed blocks (the schema had to wrap them); a save then writes it plainly.
Decoded markdown_decode_source(const model::Configuration* config, Str markdown, MdSource* source);

struct MdSourceSave {
  Encoded encoded;
  u32 kept = 0;          // source blocks written with their bytes
  bool plain = false;    // written by the writer alone: no source, or the kept bytes did not read back
  Array<u32> replaced;   // source blocks deleted or rewritten, in source order (empty when plain)
};

// Markdown for doc that keeps each source block whose nodes doc still holds in order (or, for a
// one-node block, a node equal to the one loaded in its place, as after an undo), with the gap
// before it. Other blocks are written by the writer with the source's line end, and a final line
// end when the source has one. A changed block keeps its place and the gap before it, so
// "a\n\n<!-- c -->\nold" with old edited saves as "a\n\n<!-- c -->\nnew", and a deleted block's gap
// stays after the block before it, so "a\n\n<!-- c -->\nb" with b deleted saves as "a\n\n<!-- c -->".
// A source with no block keeps its text first, as the gap before a first block: "<!-- c -->\n" with
// x typed saves as "<!-- c -->\n\nx\n".
// The result reads back as doc, or as the writer's markdown for doc reads back (an empty paragraph
// is lost either way). Otherwise changed blocks are written after a blank line instead (and the text
// of a source with no block after the children), and if that fails too the result is the writer's
// markdown, with plain set. An empty source text gives \n line ends and no final line end. saved,
// which may be &source, receives the source for the next save.
MdSourceSave markdown_encode_source(const model::Configuration* config, const model::Node* doc, const MdSource& source,
                                    MdSource* saved = nullptr);

}  // namespace iw::format
