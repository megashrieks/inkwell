#pragma once
// Selections (port of inkwell-ts selection.ts). Text, node, all and gap selections cover one
// range; a multi selection holds several of them (multi-cursor) and exposes its primary part as
// anchor/head/from/to, so code that only understands single selections keeps working against the
// primary cursor. Caret positions are positions in inline content that are not inside an atomic
// node: the caret never enters a mention, an image or anything else whose type is atomic.
//
// Selections are immutable and shared; each one keeps its document alive.
#include "model/step.h"

namespace iw::json {
struct Value;
struct Writer;
}  // namespace iw::json

namespace iw::model {

struct Transaction;

// Custom: a kind defined outside the core through a SelectionType (table cell selections).
enum class SelKind : u8 { Text, Node, All, Gap, Multi, Custom };

struct Selection;
struct SelectionType;

// A range a selection covers, as positions.
struct SelRange {
  i32 from;
  i32 to;
};

// The data of a custom selection: its type and the ranges it covers.
struct CustomSelectionData {
  mutable u32 rc;
  const SelectionType* type;
  ResolvedPos from, to;    // the first range (what from_pos and to_pos return)
  Array<SelRange> ranges;  // every range, in document order
};
void retain(const CustomSelectionData* c);
void release(const CustomSelectionData* c);

struct SelectionData {
  mutable u32 rc;
  SelKind kind;
  u32 primary = 0;  // Multi: index of the primary part
  NodeRef doc;
  ResolvedPos anchor;  // Multi: the primary part's
  ResolvedPos head;
  Array<Selection> parts;  // Multi only (each a single-range selection)
  Ref<const CustomSelectionData> custom;  // Custom only
};
void retain(const SelectionData* s);
void release(const SelectionData* s);

// A position bookmark that survives document changes (history restores selections from them).
struct Bookmark {
  SelKind kind = SelKind::Text;
  const SelectionType* type = nullptr;  // Custom
  i32 anchor = 0, head = 0;
  u32 primary = 0;
  Array<Bookmark> parts;  // Multi

  Bookmark() = default;
  Bookmark(Bookmark&&) = default;
  Bookmark& operator=(Bookmark&&) = default;
  Bookmark clone() const;
  Bookmark map(const MapView& mapping) const;
  Selection resolve(const Node* doc) const;
};

struct Selection {
  Ref<const SelectionData> d;

  explicit operator bool() const { return (bool)d; }
  SelKind kind() const { return d->kind; }
  bool is_text() const { return d->kind == SelKind::Text; }
  bool is_node() const { return d->kind == SelKind::Node; }
  bool is_all() const { return d->kind == SelKind::All; }
  bool is_gap() const { return d->kind == SelKind::Gap; }
  bool is_multi() const { return d->kind == SelKind::Multi; }
  bool is_custom() const { return d->kind == SelKind::Custom; }
  // The type of a custom selection, or null.
  const SelectionType* custom_type() const { return d->custom ? d->custom->type : nullptr; }
  const Node* doc() const { return d->doc.get(); }

  const ResolvedPos& anchor_pos() const { return d->anchor; }
  const ResolvedPos& head_pos() const { return d->head; }
  i32 anchor() const { return d->anchor.pos; }
  i32 head() const { return d->head.pos; }
  // The primary range.
  const ResolvedPos& from_pos() const;
  const ResolvedPos& to_pos() const;
  i32 from() const { return from_pos().pos; }
  i32 to() const { return to_pos().pos; }
  bool empty() const;
  // The cursor of an empty text selection, or null.
  const ResolvedPos* cursor() const { return d->kind == SelKind::Text && d->anchor.pos == d->head.pos ? &d->head : nullptr; }
  // NodeSelection: the selected node.
  const Node* node() const;
  // Every range (one per part; a custom selection can cover several).
  u32 range_count() const { return d->kind == SelKind::Multi ? d->parts.len : d->custom ? d->custom->ranges.len : 1; }
  SelRange range(u32 i) const;
  // The single-range selections this selection consists of (itself for single selections).
  u32 part_count() const { return d->kind == SelKind::Multi ? d->parts.len : 1; }
  const Selection& part(u32 i) const;
  const Selection& main() const { return d->kind == SelKind::Multi ? d->parts[d->primary] : *this; }
  u32 primary() const { return d->primary; }

  bool eq(const Selection& other) const;
  // This selection mapped into doc through mapping.
  Selection map(const Node* doc, const MapView& mapping) const;
  // The selected content (with parents, for copying).
  DocSlice content() const;
  Bookmark bookmark() const;
  void append_string(String& out) const;  // "text(3,5)", debug output

  // Replaces the selection (every part) with a slice, or deletes it; the cursor ends up after the
  // inserted content.
  void replace(Transaction& tr, const DocSlice& slice = DocSlice()) const;
  void replace_with(Transaction& tr, const Node* node) const;
};

// A selection kind defined outside the core, as a function table (static registration). Its
// selections have an anchor and a head (whatever positions the type defines) and cover one or more
// ranges; the core asks the type to map, copy and replace them.
struct SelectionType {
  Str name;  // the "type" in JSON ("cell")
  // The selection mapped into doc (any kind: a cell selection whose cells are gone becomes text).
  Selection (*map)(const Selection& sel, const Node* doc, const MapView& mapping);
  // A selection of this type from anchor and head positions (JSON, bookmarks), or a null selection
  // when they do not make one in doc (untrusted input: validate).
  Selection (*from_positions)(const Node* doc, i32 anchor, i32 head);
  DocSlice (*content)(const Selection& sel);
  // Replaces the selection with a slice (empty: deletes it) or a node, setting the selection after.
  void (*replace)(const Selection& sel, Transaction& tr, const DocSlice& slice);
  void (*replace_with)(const Selection& sel, Transaction& tr, const Node* node);
};
// Makes a type known to selection_from_json. Types are compared by address; registering twice is fine.
void register_selection_type(const SelectionType* type);
// A custom selection: ranges in document order (at least one).
Selection custom_selection(const SelectionType* type, const ResolvedPos& anchor, const ResolvedPos& head, Slice<const SelRange> ranges);

// Constructors.
Selection text_selection(const ResolvedPos& anchor, const ResolvedPos& head);
Selection text_selection(const ResolvedPos& cursor);
Selection text_selection(const Node* doc, i32 anchor, i32 head);
inline Selection text_selection(const Node* doc, i32 pos) { return text_selection(doc, pos, pos); }
// A text selection between two positions, moving either end to a valid caret position when needed.
Selection text_between(const ResolvedPos& anchor, const ResolvedPos& head, i32 bias = 0);
// pos points directly before the selected node.
Selection node_selection(const ResolvedPos& pos);
Selection node_selection(const Node* doc, i32 pos);
Selection all_selection(const Node* doc);
Selection gap_selection(const ResolvedPos& pos);
// Combines selections: sorts them, merges overlapping ones, collapses duplicates. Returns a plain
// selection when one remains. primary indexes selections (default: the last).
Selection multi_selection(Slice<const Selection> selections, i32 primary = -1);

bool node_selectable(const Node* node);
// Depth of the outermost atomic ancestor of pos (the doc excluded), or -1.
i32 atom_depth(const ResolvedPos& pos);
// Whether a text caret may sit at pos.
bool is_caret_pos(const ResolvedPos& pos);
// Moves pos out of an atomic node that contains it, to its end (dir > 0) or start.
ResolvedPos exit_atom(const ResolvedPos& pos, i32 dir);

// A valid selection from pos searching in direction dir (text_only: no node selections). Null
// selection when there is none.
Selection find_selection_from(const ResolvedPos& pos, i32 dir, bool text_only = false);
// A valid selection near pos, preferring bias; AllSelection when nothing else fits.
Selection selection_near(const ResolvedPos& pos, i32 bias = 1);
Selection selection_at_start(const Node* doc);
Selection selection_at_end(const Node* doc);

// Gap cursors: a position between blocks where no text caret can go (between two dividers).
bool gap_valid(const ResolvedPos& pos);
// The nearest valid gap position from pos in direction dir.
bool find_gap(const ResolvedPos& pos, i32 dir, bool must_move, ResolvedPos* out);

// Runs f once per part of a selection, in document order, each time with the transaction's
// selection set to that part mapped through the changes so far; the results combine into a multi
// selection at the end. f(const Selection& part, u32 index).
template<typename F> void each_part(const Selection& sel, Transaction& tr, F&& f);

// JSON: {"type":"text","anchor":1,"head":3}, node {anchor}, all, gap {pos}, multi {primary, parts}.
void selection_to_json(json::Writer& w, const Selection& sel);
// Null selection (and err) for invalid input, including positions out of range.
Selection selection_from_json(const Node* doc, const json::Value& v, const char** err = nullptr);

}  // namespace iw::model
