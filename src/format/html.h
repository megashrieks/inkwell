#pragma once
// HTML in and out of documents (port of inkwell-ts packages/format-html), without a browser.
//
// Encoding writes markup straight from the schema's to_dom specs (NodeSpec::to_dom). Inline content
// shares mark elements between adjacent nodes like a DOM serializer does, and spaces HTML would
// collapse (at a textblock's edges, after a break, in runs) are written as &nbsp;, which the parser
// reads back as spaces. Content HTML cannot carry (a node or mark without to_dom or parse rules, or
// whose to_dom output is malformed) is written in the shape of the unknown placeholders: a div
// (block) or span (inline) with data-unknown and data-json holding the node's JSON, reported as a
// loss with fallback "json". Decoding parses those into placeholders, then restores the ones whose
// type the schema knows, so such content round-trips exactly.
//
// Decoding parses HTML into the light DOM (format/dom.h) and walks it through the schema's parse
// rules (NodeSpec::parse_dom), keeping a stack of open node contexts: every node is placed where the
// content expressions allow it (loose text gets a paragraph, a stray list item gets a list, required
// nodes are filled in) and contexts close when a node fits further up. Whitespace is normalized like
// browsers render it. Markup from word processors and online document editors is cleaned up first, and
// event handlers, scripts and unsafe URLs never get through. Content that cannot be placed is
// reported as losses.
#include "format/dom.h"
#include "format/format.h"

namespace iw::format {

// The HTML format: encoding writes the document's content (not an element for the document itself).
extern const Format kHtmlFormat;

enum class HtmlWhitespace : u8 { Collapse, Preserve, Full };  // Full keeps newlines too

struct HtmlParseOptions {
  HtmlWhitespace whitespace = HtmlWhitespace::Collapse;
  const model::NodeType* top_node = nullptr;  // parse as content of this type (default: the top node)
  bool cleanup = true;                        // clean up markup from known sources
  LossLog* losses = nullptr;                  // receives what could not be placed
};

// HTML into a document (a node of the top type), into top-level content, or into a clipboard slice:
// HTML copied from inkwell (see slice_to_html) restores its open depths, other HTML is opened as far
// as possible (not through isolating nodes), so a pasted part of a paragraph joins the paragraph.
model::NodeRef parse_html(Str html, const model::Schema* schema, const HtmlParseOptions& options = {});
model::Fragment parse_html_fragment(Str html, const model::Schema* schema, const HtmlParseOptions& options = {});
model::DocSlice parse_html_slice(Str html, const model::Schema* schema, const HtmlParseOptions& options = {});
// parse_html, then placeholders written by the JSON fallback become real nodes again.
model::NodeRef decode_html(Str html, const model::Schema* schema, LossLog* losses = nullptr);

// Appends the HTML of a node's content (the document's children for a document).
void render_html(String& out, const model::Node* node, LossLog* losses = nullptr);
// Appends the HTML of a fragment.
void render_html_fragment(String& out, const model::Fragment& content, const model::Schema* schema, LossLog* losses = nullptr);
// Clipboard HTML for a slice: its first element carries the open depths (kSliceAttr).
void slice_to_html(String& out, const model::DocSlice& slice, const model::Schema* schema, LossLog* losses = nullptr);
constexpr Str kSliceAttr = "data-ink-slice";

// Plain text for the clipboard: textblocks and block leaves (through to_text) separated by a blank
// line, list items by a single newline; code keeps its newlines.
void fragment_to_text(String& out, const model::Fragment& fragment);

// Shared with parse rules: URLs that run code (javascript:, vbscript:) or data: URLs that are not
// images, and the declarations of an inline style (properties as written; compare them ignoring case).
bool unsafe_url(Str url);
struct StyleDecl {
  Str prop;
  Str value;  // trimmed, without !important
};
void parse_style(Str style, Array<StyleDecl>& out);
// The value of a style property in an element's style attribute (empty when absent).
Str style_value(const DomNode* el, Str prop);
// The text of a model value as JavaScript's String() writes it (null: empty).
void value_text(String& out, const model::Value& v);
// JavaScript's parseInt(s, 10): leading spaces, an optional sign, then digits (the rest is
// ignored). False when there are no digits.
bool parse_int(Str s, f64* out);

}  // namespace iw::format
