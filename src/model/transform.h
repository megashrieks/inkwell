#pragma once
// Document transforms. A Transform accumulates steps; the helpers build the right steps for
// structural edits (lift, wrap, split, join, set block type), mark edits, and for fitting an
// arbitrary slice into an arbitrary range. Helpers return false (and set Transform::error) when a
// step fails; the steps applied before the failure stay applied.
#include "model/step.h"

namespace iw::model {

// A node type with attrs (null: defaults) to wrap content in or to split into. A null type means
// "no override" in split type lists.
struct Wrapper {
  const NodeType* type = nullptr;
  AttrsRef attrs;
};

struct Transform {
  NodeRef doc;
  Array<Step> steps;
  Array<NodeRef> docs;  // docs[i] is the input of steps[i]
  Mapping mapping;
  const char* error = nullptr;  // why the last failing step failed

  Transform() = default;
  explicit Transform(const Node* d) : doc(d) {}
  Transform(Transform&&) = default;
  Transform& operator=(Transform&&) = default;

  const Node* before() const { return docs.len ? docs[0].get() : doc.get(); }
  bool doc_changed() const { return steps.len > 0; }

  // Applies a step. False (and error) when it fails; nothing is recorded then.
  bool step(const Step& s);
  StepResult maybe_step(const Step& s);
  void add_step(const Step& s, NodeRef new_doc);

  // Replaces [from, to) with a slice, fitting it into the document structure (never produces
  // invalid content; may do nothing when the slice cannot fit).
  bool replace(i32 from, i32 to, const DocSlice& slice = DocSlice());
  bool replace_with(i32 from, i32 to, const Fragment& content);
  bool replace_with(i32 from, i32 to, const Node* node);
  bool delete_(i32 from, i32 to);
  bool insert(i32 pos, const Fragment& content);
  bool insert(i32 pos, const Node* node);
  // Like replace, but expands the range to whole parent nodes when the slice was cut from them (paste).
  bool replace_range(i32 from, i32 to, const DocSlice& slice);
  bool replace_range_with(i32 from, i32 to, const Node* node);
  // Deletes a range, expanding it to fully covered parent nodes.
  bool delete_range(i32 from, i32 to);
  bool lift(const NodeRange& range, i32 target);
  bool join(i32 pos, i32 depth = 1);
  bool wrap(const NodeRange& range, Slice<const Wrapper> wrappers);
  // Turns the textblocks in [from, to) into type (attrs null: defaults).
  bool set_block_type(i32 from, i32 to, const NodeType* type, const Attrs* attrs = nullptr);
  // Changes the type, attrs or marks of the node at pos (type null: keep; keep_marks: keep the marks).
  bool set_node_markup(i32 pos, const NodeType* type, const Attrs* attrs, const MarkSet* marks = nullptr, bool keep_marks = true);
  bool set_node_attribute(i32 pos, Str attr, const Value& value);
  bool set_doc_attribute(Str attr, const Value& value);
  bool add_node_mark(i32 pos, const Mark* mark);
  bool remove_node_mark(i32 pos, const Mark* mark);
  bool remove_node_mark(i32 pos, const MarkType* type);
  bool set_node_marks(i32 pos, const MarkSet* marks);
  // Splits the node at pos, depth levels up. types_after overrides the type of the nodes after the
  // split (outermost first; entries with a null type keep the original).
  bool split(i32 pos, i32 depth = 1, Slice<const Wrapper> types_after = {});
  bool add_mark(i32 from, i32 to, const Mark* mark);
  // Removes mark (or every mark of type, or every mark when both are null) from [from, to).
  bool remove_mark(i32 from, i32 to, const Mark* mark);
  bool remove_mark(i32 from, i32 to, const MarkType* type);
  // Removes content and marks of the node at pos that parent_type does not allow, and fills
  // required content.
  bool clear_incompatible(i32 pos, const NodeType* parent_type, const ContentMatch* match = nullptr, bool clear_newlines = true);
};

// The depth the content of range can be lifted to; false when it cannot be lifted.
bool lift_target(const NodeRange& range, i32* target);
// Wrappers needed to wrap range in a node of type; false when it cannot be wrapped.
bool find_wrapping(const NodeRange& range, const NodeType* type, const Attrs* attrs, Array<Wrapper>& out,
                   const NodeRange* inner_range = nullptr);
// Whether splitting at pos (creating depth new nodes, optionally of types_after) is valid.
bool can_split(const Node* doc, i32 pos, i32 depth = 1, Slice<const Wrapper> types_after = {});
// Whether the nodes before and after pos can be joined.
bool can_join(const Node* doc, i32 pos);
// A joinable position at or around pos, looking up the ancestors.
bool join_point(const Node* doc, i32 pos, i32 dir, i32* out);
// A position at or near pos where a node of type can be inserted.
bool insert_point(const Node* doc, i32 pos, const NodeType* type, i32* out);
// A position at or near pos where slice can be dropped (drag and drop).
bool drop_point(const Node* doc, i32 pos, const DocSlice& slice, i32* out);
// A step that replaces [from, to) with slice, adjusting the slice (closing, wrapping or dropping
// nodes) so the result is valid. A null step when nothing would change or no fit exists.
Step replace_step_fitted(const Node* doc, i32 from, i32 to, const DocSlice& slice = DocSlice());

}  // namespace iw::model
