#pragma once
// Editor state, transactions, plugins and commands (port of inkwell-ts state.ts and plugin.ts).
//
// An EditorState is an immutable snapshot: the document, the selection, stored marks and one value
// per plugin state field. A Transaction describes a change (steps, selection, stored marks,
// metadata) and apply() turns it into the next state. Plugins are structs of function pointers
// plus instance data; a Configuration compiles a plugin list once (flattened, deduplicated, sorted
// by priority) into per-hook arrays, so dispatching a hook is a loop over a precomputed array.
#include "model/selection.h"
#include "model/transform.h"
#include "platform/platform.h"

namespace iw::model {

struct EditorState;
struct Plugin;
struct Configuration;
struct ViewLike;
struct InputRule;
using StateRef = Ref<const EditorState>;
using PluginRef = Ref<const Plugin>;

// ---------------------------------------------------------------------------------------------
// Shared objects and metadata

// Base of reference-counted values with a type-erased destructor: plugin state field values and
// transaction metadata payloads.
struct RcObject {
  mutable u32 rc = 1;
  void (*destroy)(const RcObject* self) = nullptr;
};
void retain(const RcObject* o);
void release(const RcObject* o);
using RcRef = Ref<const RcObject>;

// Identifies a metadata entry or a plugin family. Compared by address.
struct PluginKey {
  const char* name;
};
extern const PluginKey kMetaForce;      // bool: bypass the schema guards (history, collaboration, migrations)
extern const PluginKey kMetaExternal;   // bool: not from the user's interaction (remote, host app)
extern const PluginKey kMetaAppended;   // ptr: the root transaction of an appended one
extern const PluginKey kMetaAddToHistory;  // bool: false keeps the change out of the undo history
extern const PluginKey kMetaComposition;   // number: IME composition id (history groups by it)
extern const PluginKey kMetaUiEvent;       // ptr to a static string: "input", "paste", "drop"...
extern const PluginKey kMetaCloseHistory;  // bool: the next change starts a new undo event

struct MetaValue {
  bool set = false;
  i64 num = 0;             // bools and numbers
  const void* ptr = nullptr;  // borrowed pointers (the appended root transaction, static strings)
  RcRef obj;               // owned payloads
};

// ---------------------------------------------------------------------------------------------
// Transaction

// The marks an insert over [from, to) gives its text when no marks are stored, by position:
// insert_text(text, from, to) uses it, and the editor draws a composition with it. An empty range:
// the marks at from (ResolvedPos::marks; after "b" in "a **b** c", strong). A range: the marks of
// the inline node after from, less a non-inclusive mark (a link) the node at to lacks
// (ResolvedPos::marks_across; over "ld c" in "a **bold** c", strong). None when no inline node
// follows from (a range from before a paragraph). replace_selection_with, and so insert_text(text),
// asks Selection::empty() instead of from == to. That differs only for a custom selection whose
// first range is empty and a later one is not: the ranges [7,7) and [8,9) in "a **bold** c" give
// the marks of " c" (none), where insert_marks at 7 gives strong.
MarkSetRef insert_marks(const ResolvedPos& from, const ResolvedPos& to);

struct Transaction : Transform {
  u64 time = 0;  // ms; history groups changes by it
  Selection cur_selection;
  u32 cur_selection_for = 0;  // steps the selection is mapped to
  MarkSetRef stored;          // marks for the next typed text, when stored_present
  bool stored_present = false;
  u32 stored_for = 0;  // steps when the stored marks were set (any later step clears them)
  u32 updated = 0;
  struct Meta {
    const void* key;
    MetaValue value;
  };
  Array<Meta> meta;
  const EditorState* state = nullptr;  // the state the transaction started from

  Transaction() = default;
  explicit Transaction(const EditorState& from);
  Transaction(Transaction&&) = default;
  Transaction& operator=(Transaction&&) = default;

  // The selection, mapped through the steps added since it was set.
  const Selection& selection();
  Transaction& set_selection(const Selection& sel);
  bool selection_set() const;

  // Stored marks: absent (typed text takes the marks at the cursor) or an explicit set (possibly
  // empty). Cleared by any document or selection change.
  bool has_stored_marks() const { return stored_present && stored_for == steps.len; }
  const MarkSet* stored_marks() const { return has_stored_marks() ? stored.get() : nullptr; }
  Transaction& set_stored_marks(const MarkSet* marks);
  Transaction& clear_stored_marks();
  bool stored_marks_set() const;
  // Makes sure the next typed text gets exactly these marks.
  Transaction& ensure_marks(const MarkSet* marks);
  Transaction& add_stored_mark(const Mark* mark);
  Transaction& remove_stored_mark(const Mark* mark);
  Transaction& remove_stored_mark(const MarkType* type);
  Transaction& set_time(u64 t) {
    time = t;
    return *this;
  }

  // Replaces the selection (every part of a multi selection) with a slice.
  Transaction& replace_selection(const DocSlice& slice);
  // Replaces the selection with a node. Inline nodes inherit the marks at the selection.
  Transaction& replace_selection_with(const Node* node, bool inherit_marks = true);
  Transaction& delete_selection();
  // Inserts text at the selection (every cursor), inheriting the marks there.
  Transaction& insert_text(Str text);
  // Replaces [from, to) with text; the caret stays after it.
  Transaction& insert_text(Str text, i32 from, i32 to = -1);

  Transaction& set_meta(const void* key, i64 num);
  Transaction& set_meta_ptr(const void* key, const void* ptr);
  Transaction& set_meta_obj(const void* key, RcRef obj);
  const MetaValue* get_meta(const void* key) const;
  i64 meta_num(const void* key, i64 fallback = 0) const {
    const MetaValue* v = get_meta(key);
    return v ? v->num : fallback;
  }
  bool is_generic() const { return meta.empty(); }
  Transaction& scroll_into_view();
  bool scrolled_into_view() const;
  // Copies metadata and the scroll request (multi-cursor command runs).
  void adopt_meta(const Transaction& other);
};

template<typename F> void each_part(const Selection& sel, Transaction& tr, F&& f) {
  u32 n = sel.part_count();
  if (n == 1) {
    f(sel.part(0), 0u);
    return;
  }
  u32 start = tr.steps.len;
  Array<Selection> results;
  Array<u32> result_steps;
  for (u32 i = 0; i < n; i++) {
    Selection part = sel.part(i).map(tr.doc.get(), tr.mapping.view(start));
    tr.set_selection(part);
    f(part, i);
    results.push(tr.selection());
    result_steps.push(tr.steps.len);
  }
  for (u32 i = 0; i < n; i++)
    if (result_steps[i] < tr.steps.len) results[i] = results[i].map(tr.doc.get(), tr.mapping.view(result_steps[i]));
  tr.set_selection(multi_selection(results.slice(), sel.is_multi() ? (i32)sel.primary() : 0));
}

// ---------------------------------------------------------------------------------------------
// View and commands

// What commands may rely on from a view (the editor widget implements it; tests fake it).
struct ViewLike {
  StateRef state;
  bool composing = false;  // an IME composition is in progress
  bool editable = true;
  void (*dispatch)(ViewLike* view, Transaction& tr) = nullptr;
  // Optional layout queries; null means logical (textblock based) fallbacks.
  bool (*rtl_at)(ViewLike* view, i32 pos) = nullptr;
  // Start (dir -1) or end (dir 1) of the visual line containing pos.
  bool (*line_boundary)(ViewLike* view, const EditorState& state, i32 pos, i32 dir, i32* out) = nullptr;
  // The selection one visual line up or down keeping the goal column; a null selection when nothing moves.
  Selection (*vertical_move)(ViewLike* view, const EditorState& state, const Selection& sel, i32 dir, bool extend) = nullptr;
  void* user = nullptr;
};
// A view that applies transactions to its own state (tests, headless use).
void view_apply_dispatch(ViewLike* view, Transaction& tr);
struct KeyEvent;
// Offers a key press to the plugins' handle_key_down hooks in priority order (read-only views skip
// edit-only plugins). True when one handled it.
bool dispatch_key_down(ViewLike& view, const KeyEvent& event);
// Offers text typed over [from, to) to the handle_text_input hooks (input rules). False when none
// took it; the view then inserts the text itself.
bool dispatch_text_input(ViewLike& view, i32 from, i32 to, Str text);

using DispatchFn = Fn<void(Transaction&)>;

// A command: checks whether it applies to the state and, given a dispatch function, performs
// itself by dispatching a transaction. Parameters live in the small slots (no allocation).
struct Command {
  bool (*run)(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) = nullptr;
  i32 a = 0, b = 0, c = 0;
  const void* p = nullptr;
  const void* q = nullptr;
  bool multi = false;  // handles every part of a multi selection itself

  explicit operator bool() const { return run != nullptr; }
  bool operator()(const EditorState& state, const DispatchFn* dispatch = nullptr, ViewLike* view = nullptr) const {
    return run(*this, state, dispatch, view);
  }
};

// ---------------------------------------------------------------------------------------------
// Plugins

enum class CaretUnit : u8 { Char, Word, Line, LineBoundary };

// caret_move hook result: undecided (let others decide), blocked, or a new selection.
struct CaretDecision {
  enum Kind : u8 { Undecided, Block, Move } kind = Undecided;
  Selection sel;
};
// Computes where the default movement would go (lazily, at most once).
struct CaretNext {
  Selection (*compute)(const CaretNext* self) = nullptr;
  const void* ctx = nullptr;
  mutable bool done = false;
  mutable Selection value;
  const Selection& get() const {
    if (!done) {
      value = compute(this);
      done = true;
    }
    return value;
  }
};

struct KeyEvent {
  platform::Key key = platform::Key::Unknown;
  u8 mods = 0;  // platform::Mod bits
  bool composing = false;
};

struct StateInit {
  const Schema* schema = nullptr;
  const Node* doc = nullptr;
  const Selection* selection = nullptr;
};

struct StateField {
  RcRef (*init)(const Plugin* plugin, const StateInit& config, const EditorState& state) = nullptr;
  RcRef (*apply)(const Plugin* plugin, const Transaction& tr, const RcObject* value, const EditorState& old_state,
                 const EditorState& new_state) = nullptr;
  void (*to_json)(const Plugin* plugin, const RcObject* value, json::Writer& w) = nullptr;
  RcRef (*from_json)(const Plugin* plugin, const StateInit& config, const json::Value& v, const EditorState& state) = nullptr;
};

struct Props {
  // A key press. Return true when handled (keymaps install themselves here).
  bool (*handle_key_down)(const Plugin* plugin, ViewLike& view, const KeyEvent& event) = nullptr;
  // Text typed or committed by an IME, about to replace [from, to). Return true to take over.
  bool (*handle_text_input)(const Plugin* plugin, ViewLike& view, i32 from, i32 to, Str text) = nullptr;
  // Caret movement, before the default movement, for every part of the selection.
  CaretDecision (*caret_move)(const Plugin* plugin, const EditorState& state, const Selection& sel, i32 dir, CaretUnit unit,
                              bool extend, const CaretNext& next) = nullptr;
  // Input rules (markdown shortcuts); run only by a collecting runner (input_rules_plugin collect).
  Slice<const InputRule* const> input_rules;
};

struct SchemaContribution {
  Slice<const NodeSpec> nodes;
  Slice<const MarkSpec> marks;
  Str top_node;
  // Adjust any spec of the final schema (add an id attribute to every block). Runs lowest
  // priority first. Returns the spec to use (may point into storage the plugin owns).
  void (*extend_node)(const Plugin* plugin, NodeSpec* spec) = nullptr;
  void (*extend_mark)(const Plugin* plugin, MarkSpec* spec) = nullptr;
};

struct NamedCommand {
  Str name;
  Command command;
};

// Plain data for other layers, keyed by an address that layer owns: the editor view's hooks of a
// plugin (node views, decorations, plugin views), the rules a plugin adds to a serialization
// format. The model never looks inside; Configuration::extensions collects them in priority order.
struct PluginExtension {
  const void* key;
  const void* data;
};

struct PluginSpec {
  Str name = "plugin";
  const PluginKey* key = nullptr;  // plugin family; two plugins with the same key cannot be active together
  i32 priority = 100;        // higher runs first; ties keep list order
  Slice<const PluginRef> plugins;  // bundled plugins (top-level ones take precedence)
  SchemaContribution schema;
  StateField state;
  // Return false to cancel a transaction before it is applied.
  bool (*filter_transaction)(const Plugin* plugin, const Transaction& tr, const EditorState& state) = nullptr;
  // Fill out with a transaction to apply after trs (normalization); return false for none.
  bool (*append_transaction)(const Plugin* plugin, Slice<const Transaction* const> trs, const EditorState& old_state,
                             const EditorState& new_state, Transaction* out) = nullptr;
  Props props;
  // Only serves editing: left out of read-only views (with the plugins it bundles).
  bool edit_only = false;
  Slice<const NamedCommand> commands;
  Slice<const PluginExtension> extensions;
  void* data = nullptr;                      // instance data for the hooks
  void (*destroy_data)(void* data) = nullptr;  // called when the plugin is freed
};

struct Plugin {
  mutable u32 rc;
  PluginSpec spec;
  Array<PluginRef> bundled;  // owned copies of spec.plugins
  Array<NamedCommand> commands;
  Array<PluginExtension> extensions;
  const void* key() const { return spec.key ? (const void*)spec.key : (const void*)this; }
};
void retain(const Plugin* p);
void release(const Plugin* p);
PluginRef plugin_create(const PluginSpec& spec);

// A compiled plugin list. Shared by every state created from the same plugins.
struct Configuration {
  mutable u32 rc = 1;
  SchemaRef schema;
  Array<PluginRef> plugins;  // flattened, sorted by priority
  Array<const Plugin*> field_plugins;
  Array<const Plugin*> filters;
  Array<const Plugin*> appenders;
  Array<const Plugin*> edit_only;
  // Per-hook arrays, for editable and read-only views.
  Array<const Plugin*> key_down[2];
  Array<const Plugin*> text_input[2];
  Array<const Plugin*> caret_move[2];
  Array<const InputRule*> input_rules;  // every plugin's contributed rules, in priority order
  // Schema guard: types that may not be deleted or edited (empty: no guard).
  Array<const NodeType*> undeletable;
  Array<const NodeType*> uneditable;
  bool inline_undeletable = false;
  bool inline_uneditable = false;
  // Derived data other layers keep per configuration (format codecs), freed with it. Like
  // Schema::cache: at most 4 keys.
  mutable Schema::CacheSlot cache[4];

  Configuration() = default;
  Configuration(const Configuration&) = delete;
  Configuration& operator=(const Configuration&) = delete;
  ~Configuration();
  i32 field_index(const void* key) const;
  const Plugin* plugin_by_key(const void* key) const;
  const Command* command(Str name) const;
  // The data of every plugin extension with this key, in priority order (read_only: without the
  // edit-only plugins, as a read-only view needs them).
  void extensions(const void* key, Array<const void*>& out, bool read_only = false) const;
  // The data cached under key (an address the owner controls), or null.
  void* cached(const void* key) const;
  // Caches data under key (replacing and freeing what was there).
  void set_cached(const void* key, void* data, void (*free)(void* data)) const;
  bool has_guard() const { return undeletable.len || uneditable.len; }
  // Whether a transaction respects the deletable and editable flags (FORCE bypasses).
  bool guard(const Transaction& tr) const;
};
void retain(const Configuration* c);
void release(const Configuration* c);
using ConfigRef = Ref<const Configuration>;

// Compiles plugins; builds the schema from their contributions when schema is null. Returns null
// (and err) when the contributed schema is invalid.
ConfigRef configuration_create(Slice<const PluginRef> plugins, const Schema* schema = nullptr, String* err = nullptr);

// ---------------------------------------------------------------------------------------------
// EditorState

struct ApplyResult {
  StateRef state;
  // The applied transactions: the root one (moved in) and any appended by plugins. Empty when
  // filtered. Heap objects, so the appended ones can point at the root (kMetaAppended).
  Array<Transaction*> transactions;

  ApplyResult() = default;
  ApplyResult(const ApplyResult&) = delete;
  ApplyResult& operator=(const ApplyResult&) = delete;
  ApplyResult(ApplyResult&& o) : state(move(o.state)), transactions(move(o.transactions)) {}
  ~ApplyResult() {
    for (Transaction* t : transactions) heap_delete(t);
  }
};

struct EditorState {
  mutable u32 rc = 1;
  ConfigRef config;
  NodeRef doc;
  Selection selection;
  MarkSetRef stored_marks;
  bool has_stored_marks = false;
  u32 scroll_to_selection = 0;  // bumped by transactions that ask to scroll
  Array<RcRef> fields;          // plugin state values, by Configuration::field_index

  const Schema* schema() const { return config->schema.get(); }
  Transaction tr() const { return Transaction(*this); }
  const RcObject* field(const void* key) const;
  // Applies a transaction (filters, then appended transactions). The same state when filtered out.
  StateRef apply(Transaction& tr) const;
  ApplyResult apply_transaction(Transaction&& tr) const;
  bool filter_transaction(const Transaction& tr, const Plugin* ignore = nullptr) const;
  // A state with a different set of plugins (same schema); fields of plugins in both are kept.
  StateRef reconfigure(Slice<const PluginRef> plugins) const;
  // A state with another document and selection sharing this state's configuration and fields
  // (running single-range commands once per cursor).
  StateRef scoped(const Node* doc, const Selection& sel, const MarkSet* stored, bool has_stored) const;
};
void retain(const EditorState* s);
void release(const EditorState* s);

struct StateConfig {
  const Schema* schema = nullptr;  // default: the document's schema, or one built from the plugins
  const Node* doc = nullptr;       // default: the top node type filled with required content
  const Selection* selection = nullptr;  // default: the start of the document
  const MarkSet* stored_marks = nullptr;
  bool has_stored_marks = false;
  Slice<const PluginRef> plugins;
};
// Null (and err) when the schema cannot be built or no default document can be made.
StateRef state_create(const StateConfig& config, String* err = nullptr);

// JSON: {"doc": ..., "selection": ..., "storedMarks": [...], <field>: ...} for the plugins named.
struct FieldName {
  Str name;
  const Plugin* plugin;
};
void state_to_json(json::Writer& w, const EditorState& state, Slice<const FieldName> fields = {});
StateRef state_from_json(const StateConfig& config, const json::Value& v, Slice<const FieldName> fields = {}, const char** err = nullptr);

}  // namespace iw::model
