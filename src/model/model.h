#pragma once
// Editor document model: schema (node and mark types, content expressions), immutable nodes with
// structural sharing, fragments as persistent B-trees, marks, slices, resolved positions and the
// replace algorithm.
//
// Positions: entering or leaving a non-leaf node costs one position, a leaf node costs one, and
// text costs one position per UTF-8 byte. Carets only stop on grapheme boundaries, so a position
// inside a multi-byte character never reaches a selection.
//
// Memory: nodes, fragment chunks, attrs, marks and mark sets are immutable and reference counted
// (intrusive, non-atomic). A new document version shares every untouched node with the previous
// one, so an edit allocates only the path from the change to the root: O(depth + log n) objects.
// Undo history keeps inverted steps, not documents, so old versions are freed as soon as no state
// refers to them. Objects come from a per-thread size-class allocator (no per-object header).
//
// Threading: like a JavaScript realm. A schema and every object made from it belong to one thread
// at a time (reference counts and the mark intern tables are not synchronized). Parse JSON on a
// worker, build nodes on the thread that edits.
//
// Ownership in the API: functions take borrowed raw pointers (const Node*) and return owning
// references (NodeRef) for anything they may have created. Borrowed pointers are valid while some
// owner keeps the object alive.
#include "base/base.h"

namespace iw::json {
struct Value;
struct Writer;
}  // namespace iw::json

namespace iw::format {
struct DomNode;
struct DomWriter;
}  // namespace iw::format

namespace iw::model {

// ---------------------------------------------------------------------------------------------
// Allocation and reference counting

// Size-class allocator for model objects: 16-byte granularity, no header, freed by size.
void* mem_alloc(usize size);
void mem_free(void* p, usize size);

struct MemStats {
  i64 live_bytes = 0;    // bytes in model objects allocated and not yet freed (this thread)
  i64 live_objects = 0;
  i64 reserved_bytes = 0;  // slab memory held by this thread's allocator
  u64 allocs = 0;
};
MemStats mem_stats();

// Counts that never reach zero: shared constant objects.
constexpr u32 kImmortal = 0x40000000u;

// Intrusive reference to a model object. retain/release overloads exist for every refcounted type.
template<typename T> struct Ref {
  T* ptr = nullptr;

  Ref() = default;
  Ref(decltype(nullptr)) {}
  // Shares p (retains it).
  explicit Ref(T* p) : ptr(p) {
    if (p) retain(p);
  }
  // Takes over a reference the caller owns (fresh objects start at count 1).
  static Ref adopt(T* p) {
    Ref r;
    r.ptr = p;
    return r;
  }
  Ref(const Ref& o) : ptr(o.ptr) {
    if (ptr) retain(ptr);
  }
  Ref(Ref&& o) : ptr(o.ptr) { o.ptr = nullptr; }
  template<typename U>
    requires(is_same<const U, T>)
  Ref(Ref<U>&& o) : ptr(o.ptr) {
    o.ptr = nullptr;
  }
  template<typename U>
    requires(is_same<const U, T>)
  Ref(const Ref<U>& o) : ptr(o.ptr) {
    if (ptr) retain(ptr);
  }
  Ref& operator=(const Ref& o) {
    if (o.ptr) retain(o.ptr);
    T* old = ptr;
    ptr = o.ptr;
    if (old) release(old);
    return *this;
  }
  Ref& operator=(Ref&& o) {
    if (this != &o) {
      T* old = ptr;
      ptr = o.ptr;
      o.ptr = nullptr;
      if (old) release(old);
    }
    return *this;
  }
  ~Ref() {
    if (ptr) release(ptr);
  }
  T* get() const { return ptr; }
  T* operator->() const {
    IW_ASSERT(ptr);
    return ptr;
  }
  T& operator*() const {
    IW_ASSERT(ptr);
    return *ptr;
  }
  explicit operator bool() const { return ptr != nullptr; }
  // Gives up ownership without releasing.
  T* leak() {
    T* p = ptr;
    ptr = nullptr;
    return p;
  }
};
template<typename T, typename U> bool operator==(const Ref<T>& a, const Ref<U>& b) { return a.ptr == b.ptr; }
template<typename T> bool operator==(const Ref<T>& a, const T* b) { return a.ptr == b; }

// ---------------------------------------------------------------------------------------------
// Values: attribute values, JSON-like and immutable (strings, arrays and objects are shared)

enum class ValueKind : u8 { Null, Bool, Number, String, Array, Object };

struct ValueHeap;
struct ValueMember;

struct Value {
  ValueKind kind = ValueKind::Null;
  bool b = false;
  union {
    f64 num;
    const ValueHeap* heap;  // String, Array, Object
  };

  Value() : num(0) {}
  Value(bool v) : kind(ValueKind::Bool), b(v), num(0) {}
  Value(i32 v) : kind(ValueKind::Number), num((f64)v) {}
  Value(u32 v) : kind(ValueKind::Number), num((f64)v) {}
  Value(i64 v) : kind(ValueKind::Number), num((f64)v) {}
  Value(f64 v) : kind(ValueKind::Number), num(v) {}
  Value(const char*) = delete;  // would convert to bool: use Value::string() or to_value()
  Value(const Value& o);
  Value(Value&& o) : kind(o.kind), b(o.b), num(o.num) { o.kind = ValueKind::Null; }
  Value& operator=(const Value& o);
  Value& operator=(Value&& o);
  ~Value();

  static Value string(Str s);
  static Value array(Slice<const Value> items);
  // Members keep their order; keys are compared byte-wise and must be unique (equality matches
  // members by key): run untrusted members through value_members_unique first.
  static Value object(Slice<const ValueMember> members);

  bool is_null() const { return kind == ValueKind::Null; }
  bool is_number() const { return kind == ValueKind::Number; }
  bool is_string() const { return kind == ValueKind::String; }
  bool truthy() const;  // JavaScript truthiness: false, 0, "" and null are falsy
  bool bool_or(bool fallback) const { return kind == ValueKind::Bool ? b : fallback; }
  f64 number_or(f64 fallback) const { return kind == ValueKind::Number ? num : fallback; }
  i32 int_or(i32 fallback) const { return kind == ValueKind::Number ? (i32)num : fallback; }
  Str str() const;                     // String: the text, else empty
  Slice<const Value> items() const;    // Array
  Slice<const ValueMember> members() const;  // Object
  const Value& get(Str key) const;     // Object member or null
};

struct ValueMember {
  Value key;  // a string
  Value value;
};

extern const Value kNullValue;

// Drops members whose key repeats an earlier one (the first wins, as JSON lookups find it).
void value_members_unique(Array<ValueMember>& members);

// Deep equality (TS valueEq): numbers by value, arrays by items, objects by members in any order.
bool operator==(const Value& a, const Value& b);
inline bool operator!=(const Value& a, const Value& b) { return !(a == b); }
u64 hash_value(const Value& v);
// Appends the JSON text of v (debug output and test messages).
void append_value(String& out, const Value& v);

// ---------------------------------------------------------------------------------------------
// Schema

struct Node;
struct NodeType;
struct MarkType;
struct Schema;
struct Fragment;
struct Chunk;

// Attribute values of a node or mark, in the order of its type's attribute definitions.
struct Attrs {
  mutable u32 rc;
  u32 count;
  const Value* values() const { return (const Value*)(this + 1); }
  const Value& operator[](u32 i) const {
    IW_ASSERT(i < count);
    return values()[i];
  }
};
void retain(const Attrs* a);
void release(const Attrs* a);
using AttrsRef = Ref<const Attrs>;

// A named attribute value, for building attrs: attrs(type, "level", 2).
struct AttrInit {
  Str name;
  Value value;
};

// Interned per schema: equal marks are the same object, so mark equality is pointer equality.
struct Mark {
  mutable u32 rc;
  u32 hash;
  const MarkType* type;
  const Attrs* attrs;  // null when the type has no attributes
  const Value& attr(Str name) const;
};
void retain(const Mark* m);
void release(const Mark* m);
using MarkRef = Ref<const Mark>;

// A sorted (by type rank) set of marks, interned per schema. nullptr is the empty set.
struct MarkSet {
  mutable u32 rc;
  u32 count;
  u64 hash;
  const Mark* const* items() const { return (const Mark* const*)(this + 1); }
  const Mark* operator[](u32 i) const {
    IW_ASSERT(i < count);
    return items()[i];
  }
};
void retain(const MarkSet* s);
void release(const MarkSet* s);
using MarkSetRef = Ref<const MarkSet>;
inline u32 set_count(const MarkSet* s) { return s ? s->count : 0; }

// Optional flag in a spec: unset (derived default), false or true.
struct OptBool {
  u8 v = 2;
  OptBool() = default;
  OptBool(bool b) : v(b ? 1 : 0) {}
  bool set() const { return v != 2; }
  bool or_(bool fallback) const { return v == 2 ? fallback : v == 1; }
};

struct AttrSpec {
  Str name;
  Value default_value;    // used unless required
  bool required = false;  // no default: every node must supply it
  Str validate;           // type list such as "number" or "string|null"; empty: anything
};

enum class Whitespace : u8 { Unset, Normal, Pre };

// Writes the plain text of a leaf node (a hard break writes "\n", a mention "@name").
using ToTextFn = void (*)(const Node* node, String& out);
// Upgrades a saved node of a type from an older version (NodeSpec::version): appends the nodes
// that replace it to out (none drops it), allocating new JSON in arena (json::make_*). The
// children of the results are upgraded afterwards, by their own types.
using NodeMigrateFn = void (*)(const json::Value& node, u32 from, Arena& arena, Array<json::Value>& out);
// Upgrades a saved mark from an older version: writes the new JSON to out, or returns false to drop it.
using MarkMigrateFn = bool (*)(const json::Value& mark, u32 from, Arena& arena, json::Value* out);

// HTML (format/html.h). to_dom writes the markup of a node or mark (toDOM): elements with
// attributes, text, and at most one content hole, which must be its element's only child.
using NodeToDomFn = void (*)(const Node* node, format::DomWriter& w);
using MarkToDomFn = void (*)(const Mark* mark, format::DomWriter& w);
// Attributes for a parse rule's node or mark, from the matched element (style rules: el is null and
// value holds the property's value); attributes left out take their defaults. Returns false when
// the rule does not apply after all.
using GetAttrsFn = bool (*)(const format::DomNode* el, Str value, Array<AttrInit>& attrs);

// How HTML becomes a node or mark (parseDOM). The rules of all types are tried by priority, then in
// schema order (marks first).
struct ParseRule {
  Str tag;    // selector list: "p", "h1, h2", "img[src]", "ul[data-type=taskList]", "div.markdown-alert"
  Str style;  // mark rules: a style property with an optional value, "font-style=italic"
  GetAttrsFn get_attrs = nullptr;
  i32 priority = 50;
  bool ignore = false;     // the element is dropped with its content
  bool skip = false;       // the element's content is parsed without a node or mark for it
  bool consuming = true;   // false: later mark rules may match the element too
  u8 preserve_whitespace = 0;  // 0: collapsed like a browser, 1: spaces kept, 2: newlines kept too
  Str content_element;     // selector of the descendant holding the content (default: the element)
};

struct NodeSpec {
  Str name;
  Str content;  // content expression: "paragraph block*", "inline*", "(table_cell | table_header)*"
  Str marks;    // allowed marks: "_" all, "" none, names and groups; unset: all for inline content
  Str group;    // space separated groups
  bool inline_ = false;
  Slice<const AttrSpec> attrs;
  OptBool atomic;      // the caret cannot enter; moved, selected and deleted whole (default: leaves)
  OptBool wrappable;   // inline content may break across lines (default: text and non-atomic nodes)
  OptBool splittable;  // Enter splits it (default: non-leaf, non-code)
  OptBool isolating;   // editing commands never cross its boundary (table cells)
  OptBool selectable;  // can be node-selected (default: everything but text)
  bool draggable = false;
  OptBool deletable;   // false: commands refuse to delete it (a mandatory title)
  OptBool editable;    // false: its content accepts no input
  bool code = false;
  bool defining = false;
  OptBool defining_as_context;
  OptBool defining_for_content;
  Whitespace whitespace = Whitespace::Unset;
  bool linebreak_replacement = false;  // the inline leaf that stands in for "\n" (a hard break)
  OptBool allow_gap_cursor;            // override for gap cursors inside this node
  ToTextFn to_text = nullptr;
  Str role;                  // free-form role for plugins ("table", "cell")
  const void* user = nullptr;  // plugin data
  // Version of this type's saved shape. Bump it and add migrate when attrs or content change.
  u32 version = 1;
  NodeMigrateFn migrate = nullptr;
  NodeToDomFn to_dom = nullptr;
  Slice<const ParseRule> parse_dom;
};

struct MarkSpec {
  Str name;
  Slice<const AttrSpec> attrs;
  OptBool inclusive;  // typing at the mark's end extends it (default true; links set false)
  Str excludes;       // marks or groups it excludes; unset: its own type; "" allows stacking
  Str group;
  OptBool spanning;
  bool code = false;
  const void* user = nullptr;
  u32 version = 1;  // version of the saved shape (see NodeSpec::version)
  MarkMigrateFn migrate = nullptr;
  MarkToDomFn to_dom = nullptr;
  Slice<const ParseRule> parse_dom;
};

struct SchemaSpec {
  Slice<const NodeSpec> nodes;  // order matters: the first type of a group is its default
  Slice<const MarkSpec> marks;  // order sets the rank (lower ranks wrap higher ones)
  Str top_node;                 // default "doc"
};

struct AttrDef {
  Str name;
  Value default_value;
  bool has_default = false;
  u8 validate = 0;  // bit per ValueKind allowed (0: anything)
};

struct ContentMatch;

// Wrappers found by find_wrapping: the types to wrap around a node so it fits.
struct TypeList {
  const NodeType* const* types = nullptr;
  i32 count = 0;
  const NodeType* operator[](i32 i) const {
    IW_ASSERT(i >= 0 && i < count);
    return types[i];
  }
};

struct ContentEdge {
  const NodeType* type;
  const ContentMatch* next;
};

// A state of a content expression's deterministic automaton.
struct ContentMatch {
  bool valid_end = false;
  bool absorbing = true;  // every edge leads back here (true for states without edges)
  u8 repeat_min = 0;
  const ContentMatch* repeat_state = nullptr;  // start states of S* and S+: the state accepting exactly S
  Slice<const ContentEdge> edges;
  const ContentMatch* const* by_type = nullptr;  // next state by NodeType::index (null: no edge)
  const Schema* schema = nullptr;
  mutable const TypeList** wrap_cache = nullptr;  // by type index: null = not computed yet

  const ContentMatch* match_type(const NodeType* type) const;
  // Untrusted content, child by child.
  const ContentMatch* match_fragment(const Fragment& frag, i32 start = 0, i32 end = -1) const;
  // Known-valid content from this state, stopping at the first absorbing state.
  const ContentMatch* match_trusted(const Fragment& frag, i32 start = 0, i32 end = -1) const;
  // content[index..] from this state, where truth is the state the valid content is in at index.
  const ContentMatch* match_tail(const Fragment& content, i32 index, const ContentMatch* truth) const;
  bool accepts_subset_of(const ContentMatch* other) const;
  bool inline_content() const;
  // The first type in this state that can be created without required attributes.
  const NodeType* default_type() const;
  bool compatible(const ContentMatch* other) const;
  // Nodes that, inserted before after[start_index..], make it match (and end validly with to_end).
  // Returns false when impossible. truth: the state after is in at start_index (O(1) tails).
  bool fill_before(const Fragment& after, bool to_end, i32 start_index, const ContentMatch* truth, Fragment* out) const;
  bool fill_before(const Fragment& after, bool to_end, Fragment* out) const { return fill_before(after, to_end, 0, nullptr, out); }
  // Types to wrap around a node of target so it fits here, e.g. [bullet_list, list_item]. Cached.
  bool find_wrapping(const NodeType* target, TypeList* out) const;
};

struct NodeType {
  Str name;
  u16 index = 0;  // position in Schema::nodes
  const Schema* schema = nullptr;
  Slice<const Str> groups;
  Slice<const AttrDef> attrs;
  const Attrs* default_attrs = nullptr;  // null when an attribute is required
  const ContentMatch* content_match = nullptr;
  // Allowed marks: all when all_marks, else mark_allowed[rank].
  bool all_marks = true;
  const u8* mark_allowed = nullptr;
  bool is_block = true;
  bool is_text = false;
  bool inline_content = false;
  bool is_leaf = true;
  bool is_textblock = false;
  bool atomic = true;
  bool wrappable = true;
  bool splittable = false;
  bool isolating = false;
  bool selectable = true;
  bool draggable = false;
  bool deletable = true;
  bool editable = true;
  bool code = false;
  bool defining_as_context = false;
  bool defining_for_content = false;
  bool pre_whitespace = false;
  bool linebreak_replacement = false;
  i8 allow_gap_cursor = -1;  // -1 unset
  ToTextFn to_text = nullptr;
  Str role;
  const void* user = nullptr;
  u32 version = 1;
  NodeMigrateFn migrate = nullptr;
  NodeToDomFn to_dom = nullptr;
  Slice<const ParseRule> parse_dom;  // copied into the schema

  bool is_inline() const { return !is_block; }
  bool is_in_group(Str group) const;
  bool has_required_attrs() const;
  i32 attr_index(Str name) const;  // -1 when absent
  bool compatible_content(const NodeType* other) const;
  // Children valid under other are valid here too (same content expression and mark rules).
  bool same_content_rules(const NodeType* other) const;
  bool valid_content(const Fragment& content) const;
  bool allows_mark_type(const MarkType* type) const;
  bool allows_marks(const MarkSet* marks) const;
  // Every mark allowed inside other is allowed here.
  bool allows_marks_of(const NodeType* other) const;
  // The marks of the set this type allows (the set itself when all are).
  MarkSetRef allowed_marks(const MarkSet* marks) const;

  // Attributes from named values, defaults for the rest. Returns null and sets err for unknown
  // names, missing required values or values that fail validation (types without attributes
  // return null without an error).
  AttrsRef compute_attrs(Slice<const AttrInit> init, const char** err = nullptr) const;
  // Validates complete attrs (from another source) against this type.
  bool check_attrs(const Attrs* attrs, const char** err = nullptr) const;
  // attrs (of this type; null: the defaults) with one attribute replaced. Null (and err) when the
  // type has no such attribute or the value fails validation.
  AttrsRef with_attr(const Attrs* attrs, Str name, const Value& value, const char** err = nullptr) const;

  // A node of this type. attrs null: the defaults (the type must have them). Content is not checked.
  Ref<const Node> create(const Attrs* attrs = nullptr, const Fragment* content = nullptr, const MarkSet* marks = nullptr) const;
  // A node with a single child.
  Ref<const Node> create_with(const Attrs* attrs, const Node* child, const MarkSet* marks = nullptr) const;
  // Like create, but returns null when the content is invalid for the type.
  Ref<const Node> create_checked(const Attrs* attrs, const Fragment& content, const MarkSet* marks = nullptr) const;
  // Like create, but adds required content around content. Null when impossible.
  Ref<const Node> create_and_fill(const Attrs* attrs = nullptr, const Fragment* content = nullptr, const MarkSet* marks = nullptr) const;
};

struct MarkType {
  Str name;
  i32 rank = 0;
  const Schema* schema = nullptr;
  Slice<const AttrDef> attrs;
  const Attrs* default_attrs = nullptr;
  bool inclusive = true;
  bool spanning = true;
  bool code = false;
  Slice<const Str> groups;
  const u8* excluded = nullptr;  // by rank: 1 when this type excludes that one
  const Mark* instance = nullptr;  // the shared mark with default attrs (null when attrs are required)
  const void* user = nullptr;
  u32 version = 1;
  MarkMigrateFn migrate = nullptr;
  MarkToDomFn to_dom = nullptr;
  Slice<const ParseRule> parse_dom;  // copied into the schema

  bool excludes(const MarkType* other) const { return excluded[other->rank] != 0; }
  i32 attr_index(Str name) const;
  AttrsRef compute_attrs(Slice<const AttrInit> init, const char** err = nullptr) const;
  // The interned mark with these attrs (null: defaults).
  MarkRef create(const Attrs* attrs = nullptr) const;
  // The first mark of this type in the set, or null.
  const Mark* is_in_set(const MarkSet* set) const;
  MarkSetRef remove_from_set(const MarkSet* set) const;
};

struct InternTable {
  void** slots = nullptr;  // open addressing by hash; tombstone = (void*)1
  u32 cap = 0;
  u32 len = 0;
  u32 dead = 0;
};

struct Schema {
  mutable u32 rc = 1;
  Arena arena{};  // types, content automata, names
  Slice<NodeType* const> nodes;
  Slice<MarkType* const> marks;
  const NodeType* top_node_type = nullptr;
  const NodeType* text_type = nullptr;
  const NodeType* linebreak_replacement = nullptr;
  // Intern tables for marks and mark sets (mutable caches of an otherwise immutable schema).
  mutable InternTable mark_table;
  mutable InternTable set_table;
  mutable i64 live_nodes = 0;  // debug builds: nodes alive, checked when the schema is destroyed
  // Derived data plugins keep per schema (table maps), freed with the schema before its nodes are
  // checked, so cached nodes may be kept alive by it.
  struct CacheSlot {
    const void* key = nullptr;
    void* data = nullptr;
    void (*free)(void* data) = nullptr;
  };
  mutable CacheSlot cache[8];

  const NodeType* node_type(Str name) const;  // null when unknown
  const MarkType* mark_type(Str name) const;
  // The data cached under key (an address the owner controls), or null.
  void* cached(const void* key) const;
  // Caches data under key (replacing and freeing what was there). At most 8 keys per schema.
  void set_cached(const void* key, void* data, void (*free)(void* data)) const;
  // Frees every cached entry (leak checks in tests).
  void clear_cached() const;
};
void retain(const Schema* s);
void release(const Schema* s);
using SchemaRef = Ref<const Schema>;

// Builds a schema. Returns null and sets err for invalid specs (unknown types in content
// expressions, syntax errors, dead ends, no text type...).
SchemaRef schema_create(const SchemaSpec& spec, String* err = nullptr);

// Values from C++ literals: string literals become strings.
inline Value to_value(const Value& v) { return v; }
inline Value to_value(bool v) { return Value(v); }
inline Value to_value(i32 v) { return Value(v); }
inline Value to_value(u32 v) { return Value(v); }
inline Value to_value(f64 v) { return Value(v); }
inline Value to_value(Str s) { return Value::string(s); }
template<usize N> Value to_value(const char (&s)[N]) { return Value::string(Str(s, N - 1)); }

// Attrs from name/value pairs: attrs(type, "level", 2, "id", "x").
inline void attrs_collect(AttrInit*, u32) {}
template<usize N, typename V, typename... Rest> void attrs_collect(AttrInit* out, u32 i, const char (&name)[N], V&& v, Rest&&... rest) {
  out[i] = {Str(name, N - 1), to_value(v)};
  attrs_collect(out, i + 1, forward<Rest>(rest)...);
}
template<typename V, typename... Rest> void attrs_collect(AttrInit* out, u32 i, Str name, V&& v, Rest&&... rest) {
  out[i] = {name, to_value(v)};
  attrs_collect(out, i + 1, forward<Rest>(rest)...);
}
template<typename T, typename... A> AttrsRef attrs(const T* type, A&&... args) {
  static_assert(sizeof...(A) % 2 == 0, "attrs takes name/value pairs");
  AttrInit init[sizeof...(A) / 2 + 1];
  attrs_collect(init, 0, forward<A>(args)...);
  const char* err = nullptr;
  AttrsRef r = type->compute_attrs(Slice<const AttrInit>(init, sizeof...(A) / 2), &err);
  if (err) IW_PANIC("attrs for %.*s: %s", (int)type->name.len(), type->name.ptr, err);
  return r;
}

// Mark sets.
MarkSetRef mark_set_from(Slice<const Mark* const> marks);  // sorts by rank, interns
MarkSetRef add_to_set(const Mark* mark, const MarkSet* set);  // respects exclusion
MarkSetRef remove_from_set(const Mark* mark, const MarkSet* set);
bool is_in_set(const Mark* mark, const MarkSet* set);
inline bool same_set(const MarkSet* a, const MarkSet* b) { return a == b; }

// ---------------------------------------------------------------------------------------------
// Fragment: a persistent B-tree of child nodes

constexpr i32 kLeafMax = 32;
constexpr i32 kBranchMax = 32;

struct Chunk {
  mutable u32 rc;
  u8 height;  // 0: leaf of nodes
  u8 pad = 0;
  u16 width;  // items (leaf) or kids (branch)
  u32 count;  // nodes below
  u32 size;   // positions below
  const Node* const* items() const { return (const Node* const*)(this + 1); }
  const Chunk* const* kids() const { return (const Chunk* const*)(this + 1); }
};
void retain(const Chunk* c);
void release(const Chunk* c);

struct IndexOffset {
  i32 index;
  i32 offset;
};

// Visitor for nodes_between: return false to skip the node's children.
// f(const Node* node, i32 pos, const Node* parent, i32 index) -> bool

struct Fragment {
  const Chunk* root = nullptr;  // owned; null is the empty fragment

  Fragment() = default;
  Fragment(const Fragment& o) : root(o.root) {
    if (root) retain(root);
  }
  Fragment(Fragment&& o) : root(o.root) { o.root = nullptr; }
  Fragment& operator=(const Fragment& o) {
    if (o.root) retain(o.root);
    const Chunk* old = root;
    root = o.root;
    if (old) release(old);
    return *this;
  }
  Fragment& operator=(Fragment&& o) {
    if (this != &o) {
      const Chunk* old = root;
      root = o.root;
      o.root = nullptr;
      if (old) release(old);
    }
    return *this;
  }
  ~Fragment() {
    if (root) release(root);
  }

  // Joins adjacent text nodes with equal markup.
  static Fragment from_array(Slice<const Node* const> nodes);
  static Fragment from_node(const Node* node);

  i32 size() const { return root ? (i32)root->size : 0; }
  i32 child_count() const { return root ? (i32)root->count : 0; }
  bool empty() const { return root == nullptr; }
  const Node* child(i32 index) const;
  const Node* maybe_child(i32 index) const { return index >= 0 && index < child_count() ? child(index) : nullptr; }
  const Node* first_child() const { return child_count() ? child(0) : nullptr; }
  const Node* last_child() const { return child_count() ? child(child_count() - 1) : nullptr; }
  i32 height() const { return root ? root->height : 0; }

  // f(const Node* child, i32 offset, i32 index)
  template<typename F> void for_each(F&& f) const;
  template<typename F> void nodes_between(i32 from, i32 to, F&& f, i32 node_start = 0, const Node* parent = nullptr) const;
  template<typename F> void descendants(F&& f) const { nodes_between(0, size(), f); }
  // Appends children [from, to).
  void collect(i32 from, i32 to, Array<const Node*>& out) const;
  // Position offset of the child at index (size when index == child_count).
  i32 offset_at(i32 index) const;
  // The child at a position: index and its start offset. round > 0 rounds up when inside a child.
  IndexOffset find_index(i32 pos, i32 round = -1) const;
  String text_between(i32 from, i32 to, Str block_separator = Str(), Str leaf_text = Str()) const;
  void append_text_between(String& out, i32 from, i32 to, Str block_separator, Str leaf_text, bool* first) const;

  // Leading (trailing) children that are the same objects in both fragments. Shared chunks are
  // skipped unvisited, so after a local edit this is O(log n).
  i32 shared_prefix(const Fragment& other) const;
  i32 shared_suffix(const Fragment& other, i32 max = 0x7FFFFFFF) const;

  Fragment replace_child(i32 index, const Node* node) const;
  // Children [from, to) replaced by nodes, joining text at the edges. O(log n + k).
  Fragment splice(i32 from, i32 to, Slice<const Node* const> nodes) const;
  Fragment append(const Fragment& other) const;
  Fragment add_to_start(const Node* node) const;
  Fragment add_to_end(const Node* node) const;
  Fragment slice_children(i32 from, i32 to) const;
  // The content between two positions; edge children are cut.
  Fragment cut(i32 from, i32 to = 0x7FFFFFFF) const;
  bool eq(const Fragment& other) const;
  void append_string(String& out) const;  // "<child, child>" without the brackets
};

// ---------------------------------------------------------------------------------------------
// Node

struct Node {
  mutable u32 rc;
  u32 size_;  // positions: text bytes, 1 for leaves, content size + 2 otherwise
  const NodeType* type;
  const MarkSet* marks;  // owned; null = none
  // Elements only. Text nodes end here: their UTF-8 bytes start at this offset.
  const Attrs* attrs_;
  Fragment content_;

  static const Fragment& empty_fragment();

  i32 node_size() const { return (i32)size_; }
  bool is_text() const { return type->is_text; }
  bool is_block() const { return type->is_block; }
  bool is_inline() const { return !type->is_block; }
  bool is_textblock() const { return type->is_textblock; }
  bool inline_content() const { return type->inline_content; }
  bool is_leaf() const { return type->is_leaf; }
  bool is_atom() const { return type->atomic; }
  Str text() const;
  const Attrs* attrs() const { return is_text() ? nullptr : attrs_; }
  const Value& attr(Str name) const;
  const Fragment& content() const { return is_text() ? empty_fragment() : content_; }
  i32 content_size() const { return is_text() ? 0 : content_.size(); }
  i32 child_count() const { return is_text() ? 0 : content_.child_count(); }
  const Node* child(i32 index) const { return content().child(index); }
  const Node* maybe_child(i32 index) const { return content().maybe_child(index); }
  const Node* first_child() const { return content().first_child(); }
  const Node* last_child() const { return content().last_child(); }
  template<typename F> void for_each(F&& f) const { content().for_each(f); }
  template<typename F> void nodes_between(i32 from, i32 to, F&& f, i32 start_pos = 0) const {
    content().nodes_between(from, to, f, start_pos, this);
  }
  template<typename F> void descendants(F&& f) const { nodes_between(0, content_size(), f); }
  String text_content() const;
  void append_text_content(String& out) const;
  String text_between(i32 from, i32 to, Str block_separator = Str(), Str leaf_text = Str()) const;

  bool eq(const Node* other) const;
  bool same_markup(const Node* other) const;
  bool has_markup(const NodeType* type, const Attrs* attrs = nullptr, const MarkSet* marks = nullptr) const;
  // Same type, attrs and marks with other content (this node when content is the same).
  Ref<const Node> copy(const Fragment& content) const;
  Ref<const Node> mark(const MarkSet* marks) const;
  Ref<const Node> with_text(Str text) const;
  Ref<const Node> cut(i32 from, i32 to = 0x7FFFFFFF) const;

  // The node directly at pos (starting there or the text node containing it), or null.
  const Node* node_at(i32 pos) const;
  struct ChildAt {
    const Node* node;
    i32 index;
    i32 offset;
  };
  ChildAt child_after(i32 pos) const;
  ChildAt child_before(i32 pos) const;
  bool range_has_mark(i32 from, i32 to, const MarkType* type) const;
  bool range_has_mark(i32 from, i32 to, const Mark* mark) const;
  // State of the content automaton after the first index children: O(1) for the usual expressions.
  const ContentMatch* content_match_at(i32 index) const;
  bool can_replace(i32 from, i32 to, const Fragment& replacement = Node::empty_fragment(), i32 start = 0, i32 end = -1) const;
  bool can_replace_with(i32 from, i32 to, const NodeType* type, const MarkSet* marks = nullptr) const;
  bool can_append(const Node* other) const;
  // Deep validation against the schema. Returns null when valid, else a description.
  const char* check() const;
  // "doc(paragraph("a", strong("b")))"
  String to_string() const;
  void append_string(String& out) const;
};
void retain(const Node* n);
void release(const Node* n);
using NodeRef = Ref<const Node>;

// A text node (text must not be empty).
NodeRef text_node(const Schema* schema, Str text, const MarkSet* marks = nullptr);

// ---------------------------------------------------------------------------------------------
// DocSlice: content cut out of a document, with open (partial) nodes at its edges

struct DocSlice {
  Fragment content;
  i32 open_start = 0;
  i32 open_end = 0;

  i32 size() const { return content.size() - open_start - open_end; }
  bool eq(const DocSlice& other) const {
    return content.eq(other.content) && open_start == other.open_start && open_end == other.open_end;
  }
  // Inserts fragment at pos (slice coordinates). False when the content does not fit.
  bool insert_at(i32 pos, const Fragment& fragment, DocSlice* out) const;
  // Removes [from, to) (slice coordinates). False for a non-flat range.
  bool remove_between(i32 from, i32 to, DocSlice* out) const;
  // The maximum open slice for a fragment.
  static DocSlice max_open(const Fragment& fragment, bool open_isolating = true);
  void append_string(String& out) const;
};

// ---------------------------------------------------------------------------------------------
// ResolvedPos

struct PathLevel {
  const Node* node;
  i32 index;   // child index in node
  i32 offset;  // absolute position of the start of that child
};

// Path levels beyond the inline capacity (deeply nested documents). Shared by copies.
struct PathBlock {
  mutable u32 rc;
  u32 count;
  PathLevel* levels() { return (PathLevel*)(this + 1); }
  const PathLevel* levels() const { return (const PathLevel*)(this + 1); }
};
void retain(const PathBlock* b);
void release(const PathBlock* b);

// A position with its path from the document root. Holds borrowed node pointers: valid while the
// document lives.
struct ResolvedPos {
  static constexpr i32 kInline = 12;  // levels stored inline (depth 11)

  i32 pos = 0;
  i32 depth = 0;
  i32 parent_offset = 0;
  PathLevel inline_levels[kInline];  // uninitialized beyond depth
  Ref<const PathBlock> deep;  // all levels when depth + 1 > kInline

  const PathLevel& level(i32 d) const {
    IW_ASSERT(d >= 0 && d <= depth);
    return deep ? deep->levels()[d] : inline_levels[d];
  }
  i32 resolve_depth(i32 d) const { return d < 0 ? depth + d : d; }
  const Node* doc() const { return level(0).node; }
  const Node* parent() const { return level(depth).node; }
  const Node* node(i32 d) const { return level(resolve_depth(d)).node; }
  i32 index(i32 d) const { return level(resolve_depth(d)).index; }
  i32 index() const { return level(depth).index; }
  i32 index_after(i32 d) const;
  i32 index_after() const { return index_after(depth); }
  i32 start(i32 d) const;
  i32 start() const { return start(depth); }
  i32 end(i32 d) const;
  i32 end() const { return end(depth); }
  i32 before(i32 d) const;
  i32 before() const { return before(depth); }
  i32 after(i32 d) const;
  i32 after() const { return after(depth); }
  i32 text_offset() const { return pos - level(depth).offset; }
  // The node after (before) the position; text nodes are cut at the position.
  NodeRef node_after() const;
  NodeRef node_before() const;
  // The whole child after (before) the position, uncut: borrowed, no allocation.
  const Node* child_after() const;
  const Node* child_before() const;
  i32 pos_at_index(i32 index, i32 d) const;
  // Marks typed text gets at this position.
  MarkSetRef marks() const;
  // Marks of the content after this position that survive up to end (null: not inline content).
  bool marks_across(const ResolvedPos& end, MarkSetRef* out) const;
  i32 shared_depth(i32 pos) const;
  bool same_parent(const ResolvedPos& other) const { return depth == other.depth && start() == other.start(); }
  void append_string(String& out) const;  // "paragraph_0/text:3"
};

// Resolves pos (0..content size) in doc.
ResolvedPos resolve(const Node* doc, i32 pos);
inline bool pos_valid(const Node* doc, i32 pos) { return pos >= 0 && pos <= doc->content_size(); }
// Whether pos falls inside a UTF-8 sequence of a text node: never a valid place for an edit.
bool inside_char(const ResolvedPos& pos);

// A range of sibling blocks around two positions.
struct NodeRange {
  ResolvedPos from;
  ResolvedPos to;
  i32 depth = 0;
  i32 start() const { return from.before(depth + 1); }
  i32 end() const { return to.after(depth + 1); }
  const Node* parent() const { return from.node(depth); }
  i32 start_index() const { return from.index(depth); }
  i32 end_index() const { return to.index_after(depth); }
};

using NodePred = bool (*)(const Node* node, const void* ctx);
// The block range around from..to (to defaults to from), optionally the innermost one whose parent
// passes pred. False when there is none.
bool block_range(const ResolvedPos& from, const ResolvedPos& to, NodeRange* out, NodePred pred = nullptr, const void* ctx = nullptr);

// ---------------------------------------------------------------------------------------------
// Node operations

DocSlice node_slice(const Node* node, i32 from, i32 to, bool include_parents = false);
inline DocSlice node_slice(const Node* node, i32 from) { return node_slice(node, from, node->content_size()); }

// Replaces [from, to) of doc with slice. Returns null and sets err when the result would be
// invalid (the slice does not fit).
NodeRef node_replace(const Node* doc, i32 from, i32 to, const DocSlice& slice, const char** err = nullptr);

// ---------------------------------------------------------------------------------------------
// Performance counters (op budgets in tests, the perf HUD). Off by default: a branch per site.

// TextBytes: bytes copied into new text nodes.
enum class Counter : u8 { Node, Chunk, Resolve, StateApply, TextBytes, Count };
extern bool g_perf_on;
extern u64 g_perf_counts[64];  // Counter values first, then the counters perf.h registers by name
IW_INLINE void perf_count(Counter c, u64 n = 1) {
  if (IW_UNLIKELY(g_perf_on)) g_perf_counts[(u32)c] += n;
}

// ---------------------------------------------------------------------------------------------
// Template implementations

namespace detail {
template<typename F> void for_each_chunk(const Chunk* c, F& f, i32 pos, i32 index);
template<typename F> bool walk_between(const Chunk* c, i32 from, i32 to, F& f, i32 node_start, const Node* parent, i32 pos, i32 index);
}  // namespace detail

template<typename F> void detail::for_each_chunk(const Chunk* c, F& f, i32 pos, i32 index) {
  if (c->height == 0) {
    const Node* const* items = c->items();
    for (u32 i = 0; i < c->width; i++) {
      const Node* n = items[i];
      f(n, pos, index++);
      pos += n->node_size();
    }
    return;
  }
  const Chunk* const* kids = c->kids();
  for (u32 k = 0; k < c->width; k++) {
    for_each_chunk(kids[k], f, pos, index);
    pos += (i32)kids[k]->size;
    index += (i32)kids[k]->count;
  }
}

template<typename F> void Fragment::for_each(F&& f) const {
  if (root) detail::for_each_chunk(root, f, 0, 0);
}

template<typename F>
bool detail::walk_between(const Chunk* c, i32 from, i32 to, F& f, i32 node_start, const Node* parent, i32 pos, i32 index) {
  if (c->height == 0) {
    const Node* const* items = c->items();
    for (u32 i = 0; i < c->width && pos < to; i++) {
      const Node* child = items[i];
      i32 end = pos + child->node_size();
      if (end > from) {
        bool descend = f(child, node_start + pos, parent, index + (i32)i);
        i32 csize = child->content_size();
        if (descend && csize) {
          i32 start = pos + 1;
          child->content().nodes_between(max(0, from - start), min(csize, to - start), f, node_start + start, child);
        }
      }
      pos = end;
    }
    return pos < to;
  }
  const Chunk* const* kids = c->kids();
  for (u32 k = 0; k < c->width && pos < to; k++) {
    const Chunk* kid = kids[k];
    if (pos + (i32)kid->size > from) walk_between(kid, from, to, f, node_start, parent, pos, index);
    pos += (i32)kid->size;
    index += (i32)kid->count;
  }
  return pos < to;
}

template<typename F> void Fragment::nodes_between(i32 from, i32 to, F&& f, i32 node_start, const Node* parent) const {
  if (root) detail::walk_between(root, from, to, f, node_start, parent, 0, 0);
}

}  // namespace iw::model
