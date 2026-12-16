#pragma once
// A light HTML DOM (port of inkwell-ts format-html dom.ts) and the writer of toDOM output.
//
// dom_parse builds a small tree from HTML for the HTML parser (format/html.h) and for parse rules
// to read: attributes, text content, and CSS selector matching (tag, *, #id, .class, [attr],
// [attr=value] with the ^= $= *= ~= |= operators, descendant and child combinators, comma lists).
// Tree construction follows the common HTML rules (void elements, raw text elements, character
// references, implied end tags for p, li, dt/dd, tr, td/th and option) without being a full HTML5
// tree builder: html, head and body tags are transparent, so everything ends up in the body.
// Input is untrusted: any bytes parse, and the builder keeps an explicit stack (deep nesting costs
// no native stack). Nodes live in an arena and point into the input where they can, so the input
// must outlive the tree.
//
// DomWriter renders what a node's or mark's to_dom writes (model::NodeSpec::to_dom) straight to
// markup, one call per element, attribute and content hole:
//   w.open("ol"); if (start != 1) w.attr("start", start); w.hole(); w.close();
#include "base/base.h"

namespace iw::model {
struct Value;
}  // namespace iw::model

namespace iw::format {

enum class DomKind : u8 { Element, Text };

struct DomAttr {
  Str name;  // lowercase
  Str value;
};

struct DomNode {
  DomKind kind = DomKind::Element;
  Str name;   // elements: the lowercase tag name
  Str value;  // text nodes: the decoded text
  DomAttr* attrs = nullptr;
  u32 attr_count = 0;
  u32 attr_cap = 0;
  DomNode* parent = nullptr;
  DomNode* first = nullptr;
  DomNode* last = nullptr;
  DomNode* next = nullptr;
  DomNode* prev = nullptr;

  bool is_element() const { return kind == DomKind::Element; }
  bool is_text() const { return kind == DomKind::Text; }
  // The value of an attribute (name in lowercase), or null.
  const Str* attr(Str name) const;
  Str attr_or(Str name, Str fallback = Str()) const {
    const Str* v = attr(name);
    return v ? *v : fallback;
  }
  bool has_attr(Str name) const { return attr(name) != nullptr; }
  // Whether the class attribute lists name.
  bool has_class(Str name) const;
  const DomNode* first_element() const;
  const DomNode* next_element() const;
  // Appends the text of every text node below (textContent).
  void text_content(String& out) const;
  // Selector matching. Selectors the engine does not support match nothing.
  bool matches(Str selector) const;
  const DomNode* query(Str selector) const;  // the first matching descendant, in document order
  void query_all(Str selector, Array<DomNode*>& out) const;
};

// A compiled selector (arena allocated).
struct DomSelector;
const DomSelector* dom_selector(Str source, Arena& arena);  // null when unsupported
bool dom_matches(const DomNode* el, const DomSelector* selector);

// Parses HTML into a tree and returns its body element.
DomNode* dom_parse(Str html, Arena& arena);

// Tree editing (source cleanup).
DomNode* dom_element(Arena& arena, Str tag);
void dom_insert_before(DomNode* parent, DomNode* child, DomNode* ref);  // ref null: append
void dom_remove(DomNode* node);
void dom_unwrap(DomNode* el);  // replaces el by its children
void dom_set_attr(Arena& arena, DomNode* el, Str name, Str value);
void dom_remove_attr(DomNode* el, Str name);

// Appends text with its character references decoded (named ones from a common subset, every
// numeric one; references need their semicolon).
void decode_entities(String& out, Str text);
// Escapes text for element content (& < >) or attribute values (& " <).
void escape_html(String& out, Str text);
void escape_attr(String& out, Str text);

// ---------------------------------------------------------------------------------------------
// Writing toDOM output

// Elements nest: open, then attributes, then children (text, elements and at most one content
// hole), and close ends the element opened last. Attributes named on* are never written. Output
// HTML cannot hold (an invalid tag name, children in a void element, a hole that is not its
// element's only child, a second top-level element, unbalanced closes) sets failed: the format
// then falls back (to JSON for nodes).
struct DomWriter {
  String* out = nullptr;
  // Marks: without a hole, the content goes before the outermost close tag.
  bool implicit_hole = false;
  bool failed = false;
  usize hole_at = (usize)-1;  // offset of the content hole in out

  void open(Str tag);
  void attr(Str name, Str value);
  void attr(Str name, f64 value);
  void attr(Str name, i32 value) { attr(name, (f64)value); }
  // An attribute from a model value: null and false are left out, true writes a flag, numbers and
  // strings their text (format/html.cpp).
  void attr_value(Str name, const model::Value& value);
  void flag(Str name);  // a boolean attribute (name="")
  void text(Str text);
  void hole();
  void close();
  // <tag>content</tag>
  void wrap(Str tag) {
    open(tag);
    hole();
    close();
  }
  // Ends the output: false when it failed or left elements open.
  bool finish();

  struct Level {
    Str tag;
    bool children = false;
    bool hole = false;
    bool is_void = false;
  };
  Level stack[16];
  u32 depth = 0;
  u32 roots = 0;
  bool in_tag = false;  // the start tag of the open element is not closed yet (attributes go there)

 private:
  bool child();
  void end_tag();
};

}  // namespace iw::format
