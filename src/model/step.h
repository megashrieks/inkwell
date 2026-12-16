#pragma once
// Steps and position mapping.
//
// A step is an atomic, invertible, serializable document change. Every step produces a StepMap
// describing the ranges it replaced, so positions (selections, decorations, collaborator cursors)
// can be mapped through changes. Steps are immutable and shared (reference counted).
#include "model/model.h"

namespace iw::model {

// ---------------------------------------------------------------------------------------------
// Mapping

enum : u8 { kDelBefore = 1, kDelAfter = 2, kDelAcross = 4, kDelSide = 8 };

struct MapResult {
  i32 pos = 0;
  u8 del_info = 0;
  i64 recover = -1;  // -1: none
  // The position's side (chosen by assoc) was deleted.
  bool deleted() const { return (del_info & kDelSide) != 0; }
  bool deleted_before() const { return (del_info & (kDelBefore | kDelAcross)) != 0; }
  bool deleted_after() const { return (del_info & (kDelAfter | kDelAcross)) != 0; }
  bool deleted_across() const { return (del_info & kDelAcross) != 0; }
};

// The ranges a step replaced, as up to two [start, old size, new size] triples (no allocation).
struct StepMap {
  i32 ranges[6] = {};
  u8 count = 0;  // triples

  static StepMap make(i32 start, i32 old_size, i32 new_size) {
    StepMap m;
    m.ranges[0] = start, m.ranges[1] = old_size, m.ranges[2] = new_size;
    m.count = 1;
    return m;
  }
  static StepMap make2(i32 s0, i32 o0, i32 n0, i32 s1, i32 o1, i32 n1) {
    StepMap m = make(s0, o0, n0);
    m.ranges[3] = s1, m.ranges[4] = o1, m.ranges[5] = n1;
    m.count = 2;
    return m;
  }
  // A map that shifts everything by n (insertion at 0 for n > 0, deletion for n < 0).
  static StepMap offset(i32 n) { return n == 0 ? StepMap() : n < 0 ? make(0, -n, 0) : make(0, 0, n); }

  i32 recover(i64 value) const;
  MapResult map_result(i32 pos, i32 assoc = 1) const;
  i32 map(i32 pos, i32 assoc = 1) const;
  bool touches(i32 pos, i64 recover) const;
  // f(old_start, old_end, new_start, new_end) for each changed range.
  template<typename F> void for_each(F&& f) const {
    i32 shift = 0;
    for (u32 i = 0; i < count; i++) {
      i32 start = ranges[i * 3], old_size = ranges[i * 3 + 1], new_size = ranges[i * 3 + 2];
      f(start, start + old_size, start + shift, start + shift + new_size);
      shift += new_size - old_size;
    }
  }
  // The map from the new document back to the old one. Unused slots are converted too, so
  // recover gives the same answers on the inverse.
  StepMap invert() const {
    StepMap m;
    m.count = count;
    i32 shift = 0;
    for (u32 i = 0; i < 2; i++) {
      i32 start = ranges[i * 3], old_size = ranges[i * 3 + 1], new_size = ranges[i * 3 + 2];
      m.ranges[i * 3] = start + shift;
      m.ranges[i * 3 + 1] = new_size;
      m.ranges[i * 3 + 2] = old_size;
      shift += new_size - old_size;
    }
    return m;
  }
};
static_assert(sizeof(StepMap) == 28);

// A run of step maps with mirror pairs, borrowed from a Mapping (or a single StepMap).
struct MapView {
  const StepMap* maps = nullptr;
  u32 from = 0, to = 0;
  const i32* mirror = nullptr;  // pairs of map indices that undo each other
  u32 mirror_len = 0;

  i32 get_mirror(u32 n) const;
  MapResult map_result(i32 pos, i32 assoc = 1) const;
  i32 map(i32 pos, i32 assoc = 1) const;
};
inline MapView map_view(const StepMap& m) { return MapView{&m, 0, 1}; }

// A pipeline of step maps, with mirror tracking so positions survive undo/redo and rebasing.
struct Mapping {
  Array<StepMap> maps;
  Array<i32> mirror;

  Mapping() = default;
  Mapping(Mapping&&) = default;
  Mapping& operator=(Mapping&&) = default;
  Mapping clone() const;

  u32 len() const { return maps.len; }
  MapView view(u32 from = 0, u32 to = 0xFFFFFFFFu) const {
    return MapView{maps.data, from, min(to, maps.len), mirror.data, mirror.len};
  }
  operator MapView() const { return view(); }
  void append_map(const StepMap& map, i32 mirrors = -1);
  void append_mapping(const MapView& other);
  void append_mapping_inverted(const MapView& other);
  Mapping invert() const;
  i32 get_mirror(u32 n) const { return view().get_mirror(n); }
  void set_mirror(u32 n, u32 m) {
    mirror.push((i32)n);
    mirror.push((i32)m);
  }
  i32 map(i32 pos, i32 assoc = 1) const { return view().map(pos, assoc); }
  MapResult map_result(i32 pos, i32 assoc = 1) const { return view().map_result(pos, assoc); }
};

// ---------------------------------------------------------------------------------------------
// Steps

enum class StepKind : u8 {
  Replace,
  ReplaceAround,
  AddMark,
  RemoveMark,
  AddNodeMark,
  RemoveNodeMark,
  SetNodeMarks,
  Attr,
  DocAttr,
};

struct StepData {
  mutable u32 rc;
  StepKind kind;
  bool structure;  // Replace/ReplaceAround: fail when the replaced range has content
  i32 from, to;    // Replace, ReplaceAround, AddMark, RemoveMark; pos in from for node steps
  i32 gap_from, gap_to, insert;  // ReplaceAround
  DocSlice slice;    // Replace, ReplaceAround
  MarkRef mark;      // AddMark, RemoveMark, AddNodeMark, RemoveNodeMark
  MarkSetRef marks;  // SetNodeMarks (null = empty mark set)
  Value attr;        // Attr, DocAttr: the attribute name (a string)
  Value value;       // Attr, DocAttr
};
void retain(const StepData* s);
void release(const StepData* s);

struct StepResult {
  NodeRef doc;                    // null when the step failed
  const char* failed = nullptr;  // why
  bool ok() const { return failed == nullptr; }
};

struct Step {
  Ref<const StepData> d;

  StepKind kind() const { return d->kind; }
  explicit operator bool() const { return (bool)d; }
  StepResult apply(const Node* doc) const;
  StepMap get_map() const;
  // The step that undoes this one, given the document it was applied to.
  Step invert(const Node* doc) const;
  // This step mapped through a mapping; a null step when its range was deleted.
  Step map(const MapView& mapping) const;
  // This step followed by other as one step, or a null step when they cannot merge.
  Step merge(const Step& other) const;
  void append_string(String& out) const;  // debug form
};

Step replace_step(i32 from, i32 to, const DocSlice& slice, bool structure = false);
Step replace_around_step(i32 from, i32 to, i32 gap_from, i32 gap_to, const DocSlice& slice, i32 insert, bool structure = false);
Step add_mark_step(i32 from, i32 to, const Mark* mark);
Step remove_mark_step(i32 from, i32 to, const Mark* mark);
Step add_node_mark_step(i32 pos, const Mark* mark);
Step remove_node_mark_step(i32 pos, const Mark* mark);
Step set_node_marks_step(i32 pos, const MarkSet* marks);
Step attr_step(i32 pos, Str attr, const Value& value);
Step doc_attr_step(Str attr, const Value& value);

// Replaces [from, to) of doc with slice; the StepResult carries the failure reason.
StepResult step_result_from_replace(const Node* doc, i32 from, i32 to, const DocSlice& slice);

}  // namespace iw::model
