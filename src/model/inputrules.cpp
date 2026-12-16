// Input rules: the typing driver, the built-in rule kinds as edit plans over the matched text, and
// the Backspace revert of the rule that fired last.
#include "model/inputrules.h"

namespace iw::model {

i32 inline_text_into(const Node* parent, i32 from, i32 to, char* dst, i32 cap);

void retain(const InputRule* r) { r->rc++; }

void release(const InputRule* r) {
  if (--r->rc) return;
  regex_free(r->re);
  heap_delete((InputRule*)r);
}

// A rule around a compiled pattern; the constructors give it its kind. Patterns are code, so an
// invalid one panics.
static InputRule* rule_with_pattern(Str pattern, Str flags) {
  String err;
  Regex* re = regex_compile(pattern, flags, &err);
  if (!re) IW_PANIC("input rule /%.*s/: %s", (int)pattern.len(), pattern.ptr, err.c_str());
  InputRule* r = heap_new<InputRule>();
  r->re = re;
  return r;
}

// ------------------------------------------------------------------------------------------
// Match geometry

// A match in the rule window (the text before the cursor, then the typed text). The match's window
// offsets [m.start[0], m.end[0]) cover document positions [start, sel_from) followed by the typed
// text replacing [sel_from, end). Offsets at or after typed_at map to sel_from (where the typed
// text begins in the document).
struct RuleText {
  Str window;
  const RegexMatch& m;
  Str matched;
  i32 start, sel_from, end;
  i32 typed_at;

  RuleText(Str w, const RegexMatch& match, i32 s, i32 sf, i32 e)
      : window(w), m(match), matched(match.group(w, 0)), start(s), sel_from(sf), end(e),
        typed_at(match.start[0] + (sf - s)) {}
  i32 at(i32 offset) const { return offset < typed_at ? start + (offset - m.start[0]) : sel_from; }
  // The matched text between two window offsets, cut at the end of the match; empty from an offset
  // before the match (a group in a lookbehind).
  Str part(i32 from, i32 to) const {
    if (from < m.start[0] || to <= from) return Str();
    return sub(matched, (usize)(from - m.start[0]), (usize)(to - from));
  }
};

// ------------------------------------------------------------------------------------------
// Edit plans

// One edit of a built-in rule, in the positions of the document the edits before it leave. A plan
// lists its edits in the order they apply, which is the order of the transaction's steps (the
// history groups a transaction with the typing before it by the first step).
struct RuleEdit {
  enum Kind : u8 { Replace, AddMark, Wrap, Retype };
  Kind kind = Replace;
  bool join = false;               // Wrap: join the wrapper with the node of its type before it
  i32 from = 0, to = 0;            // Wrap, Retype: a position in the textblock
  Str text;                        // Replace: the new text; empty deletes
  const NodeType* type = nullptr;  // Wrap, Retype
};

struct EditPlan {
  static constexpr u32 kMaxEdits = 3;
  RuleEdit edits[kMaxEdits];
  u32 count = 0;
  String text;     // composed text a Replace edit points into
  AttrsRef attrs;  // Wrap, Retype
  MarkRef mark;    // AddMark
  const MarkType* unstore = nullptr;  // dropped from the stored marks after the edits

  RuleEdit& add(RuleEdit::Kind kind, i32 from, i32 to) {
    IW_ASSERT(count < kMaxEdits);
    RuleEdit& e = edits[count++];
    e.kind = kind;
    e.from = from;
    e.to = to;
    return e;
  }
};

// Wraps the textblock at e.from in a node of e.type, with whatever nodes the schema needs between.
static bool wrap_textblock(Transaction& tr, const RuleEdit& e, const Attrs* attrs) {
  ResolvedPos at = resolve(tr.doc.get(), e.from);
  NodeRange range;
  Array<Wrapper> wrappers;
  if (!block_range(at, at, &range) || !find_wrapping(range, e.type, attrs, wrappers)) return false;
  if (!tr.wrap(range, wrappers.slice())) return false;
  if (e.join && can_join(tr.doc.get(), e.from - 1)) tr.join(e.from - 1);
  return true;
}

// Text edits stay inside the textblock and never cancel a plan; a structural edit that the
// document refuses does.
static bool run_plan(const EditPlan& plan, Transaction& tr) {
  for (u32 i = 0; i < plan.count; i++) {
    const RuleEdit& e = plan.edits[i];
    bool ok = true;
    switch (e.kind) {
      case RuleEdit::Replace:
        if (e.text.len()) tr.insert_text(e.text, e.from, e.to);
        else if (e.from < e.to) tr.delete_(e.from, e.to);
        break;
      case RuleEdit::AddMark: tr.add_mark(e.from, e.to, plan.mark.get()); break;
      case RuleEdit::Wrap: ok = wrap_textblock(tr, e, plan.attrs.get()); break;
      case RuleEdit::Retype: ok = tr.set_block_type(e.from, e.from, e.type, plan.attrs.get()); break;
    }
    if (!ok) return false;
  }
  if (plan.unstore) tr.remove_stored_mark(plan.unstore);
  return true;
}

using RulePlanner = bool (*)(const InputRule* rule, const EditorState& state, const RuleText& t, EditPlan& plan);

static bool run_planned(RulePlanner planner, const InputRule* rule, const EditorState& state, Str text, const RegexMatch& m,
                        i32 start, i32 sel_from, i32 end, Transaction* out) {
  RuleText t(text, m, start, sel_from, end);
  EditPlan plan;
  if (!planner(rule, state, t, plan)) return false;
  Transaction tr = state.tr();
  if (!run_plan(plan, tr)) return false;
  *out = move(tr);
  return true;
}

// The handler of a built-in kind: plans the edits, then builds the transaction from the plan.
template<RulePlanner planner>
static bool planned_handler(const InputRule* rule, const EditorState& state, Str text, const RegexMatch& m, i32 start, i32 end,
                            Transaction* out) {
  return run_planned(planner, rule, state, text, m, start, end, end, out);
}

static AttrsRef attrs_for(const InputRule* rule, const NodeType* type, const RuleText& t) {
  return rule->attrs ? rule->attrs(rule, type, t.window, t.m) : AttrsRef();
}

// ------------------------------------------------------------------------------------------
// Rule kinds

// The replacement takes the place of group 1 when that matched text, else of the whole match.
// When the group ends strictly before the typed text, edit the typed range and the group range
// separately (higher offset first) so intervening inline nodes and marks are preserved untouched.
// Otherwise replace [at(group.start), end) in one step, keeping typed text before/after the group.
static bool plan_replacement(const InputRule* rule, const EditorState&, const RuleText& t, EditPlan& plan) {
  const RegexMatch& m = t.m;
  u32 g = m.has(1) && m.end[1] > m.start[1] ? 1 : 0;
  if (m.end[g] < t.typed_at) {
    Str typed_tail = t.part(t.typed_at, m.end[0]);
    if (typed_tail.len() || t.sel_from < t.end) plan.add(RuleEdit::Replace, t.sel_from, t.end).text = typed_tail;
    plan.add(RuleEdit::Replace, t.at(m.start[g]), t.at(m.end[g])).text = rule->replacement.str();
    return true;
  }
  Str prefix = t.part(t.typed_at, m.start[g]);
  Str suffix = t.part(m.end[g], m.end[0]);
  Str text = rule->replacement.str();
  if (prefix.len() || suffix.len()) {
    plan.text.buf.reserve((u32)(prefix.len() + text.len() + suffix.len() + 1));
    plan.text.append(prefix);
    plan.text.append(text);
    plan.text.append(suffix);
    text = plan.text.str();
  }
  plan.add(RuleEdit::Replace, t.at(m.start[g]), t.end).text = text;
  return true;
}

InputRuleRef input_rule(Str pattern, Str replacement, Str flags, const InputRuleOptions& options) {
  InputRule* r = rule_with_pattern(pattern, flags);
  r->handler = planned_handler<plan_replacement>;
  r->replacement = String(replacement);
  r->options = options;
  return InputRuleRef::adopt(r);
}

InputRuleRef input_rule(Str pattern, InputRuleHandler handler, const void* data, Str flags, const InputRuleOptions& options) {
  InputRule* r = rule_with_pattern(pattern, flags);
  r->handler = handler;
  r->data = data;
  r->options = options;
  return InputRuleRef::adopt(r);
}

// The matched text goes and the textblock gets wrapped. The join with a node of the same type right
// before the textblock is decided on the document before the edits: nothing before the textblock
// changes.
static bool plan_wrap(const InputRule* rule, const EditorState& state, const RuleText& t, EditPlan& plan) {
  const NodeType* type = state.schema()->node_type(rule->type_name.str());
  if (!type) return false;
  plan.attrs = attrs_for(rule, type, t);
  plan.add(RuleEdit::Replace, t.start, t.end);
  RuleEdit& wrap = plan.add(RuleEdit::Wrap, t.start, t.start);
  wrap.type = type;
  const Node* prev = resolve(state.doc.get(), t.start - 1).child_before();
  wrap.join = prev && prev->type == type && (!rule->join || rule->join(rule, t.window, t.m, prev));
  return true;
}

InputRuleRef wrapping_input_rule(Str pattern, Str type, RuleAttrsFn attrs, RuleJoinFn join, const void* data) {
  InputRule* r = rule_with_pattern(pattern, Str());
  r->handler = planned_handler<plan_wrap>;
  r->type_name = String(type);
  r->attrs = attrs;
  r->join = join;
  r->data = data;
  return InputRuleRef::adopt(r);
}

// The matched text goes and the textblock changes type, where its parent allows that type.
static bool plan_retype(const InputRule* rule, const EditorState& state, const RuleText& t, EditPlan& plan) {
  const NodeType* type = state.schema()->node_type(rule->type_name.str());
  if (!type) return false;
  ResolvedPos at = resolve(state.doc.get(), t.start);
  if (at.depth < 1 || !at.node(-1)->can_replace_with(at.index(-1), at.index_after(-1), type)) return false;
  plan.attrs = attrs_for(rule, type, t);
  plan.add(RuleEdit::Replace, t.start, t.end);
  plan.add(RuleEdit::Retype, t.start, t.start).type = type;
  return true;
}

InputRuleRef textblock_type_input_rule(Str pattern, Str type, RuleAttrsFn attrs, const void* data) {
  InputRule* r = rule_with_pattern(pattern, Str());
  r->handler = planned_handler<plan_retype>;
  r->type_name = String(type);
  r->attrs = attrs;
  r->data = data;
  return InputRuleRef::adopt(r);
}

// Whether text in [from, to) has a mark that excludes type.
static bool excluded_by_marks(const Node* doc, i32 from, i32 to, const MarkType* type) {
  bool hit = false;
  doc->nodes_between(from, to, [&](const Node* node, i32, const Node*, i32) {
    for (u32 i = 0; !hit && i < set_count(node->marks); i++) {
      const MarkType* other = (*node->marks)[i]->type;
      hit = other != type && other->excludes(type);
    }
    return !hit;
  });
  return hit;
}

// The last group gets the mark; the delimiters around it go, apart from leading whitespace of the
// match. The typed text can only be part of the closing delimiter: it is not in the document to be
// marked. Once the delimiters are gone, the group starts at min(inner_from, start + lead) so a
// group that starts inside leading whitespace keeps that whitespace inside the marked range.
static bool plan_mark(const InputRule* rule, const EditorState& state, const RuleText& t, EditPlan& plan) {
  const MarkType* type = state.schema()->mark_type(rule->type_name.str());
  const RegexMatch& m = t.m;
  u32 g = m.groups - 1;
  if (!type || g == 0 || !m.has(g) || m.end[g] == m.start[g] || m.end[g] > t.typed_at) return false;
  i32 inner_from = t.at(m.start[g]), inner_to = t.at(m.end[g]);
  if (excluded_by_marks(state.doc.get(), inner_from, inner_to, type)) return false;
  AttrsRef attrs = attrs_for(rule, nullptr, t);
  plan.mark = type->create(attrs.get());
  if (!plan.mark) return false;
  i32 marked = min(inner_from, t.start + (i32)(t.matched.len() - js_trim_start(t.matched).len()));
  plan.add(RuleEdit::Replace, inner_to, t.end);
  if (marked < inner_from) plan.add(RuleEdit::Replace, marked, inner_from);
  plan.add(RuleEdit::AddMark, marked, marked + (m.end[g] - m.start[g]));
  plan.unstore = type;
  return true;
}

InputRuleRef mark_input_rule(Str pattern, Str mark, RuleAttrsFn attrs, Str flags, const void* data) {
  InputRule* r = rule_with_pattern(pattern, flags);
  r->handler = planned_handler<plan_mark>;
  r->type_name = String(mark);
  r->attrs = attrs;
  r->data = data;
  r->options.in_code_mark = false;
  return InputRuleRef::adopt(r);
}

// ------------------------------------------------------------------------------------------
// The typing driver

static constexpr i32 kRuleWindow = 500;  // bytes before the cursor that patterns see

// Whether a content offset falls inside an inline node (not between the parent's children).
static bool inside_inline(const Node* parent, i32 offset) {
  Node::ChildAt c = parent->child_after(offset);
  return c.node && !c.node->is_text() && c.offset < offset;
}

// Zero-allocation equivalent of checking ResolvedPos::marks() for any mark with type->code.
static bool pos_has_code_mark(const ResolvedPos& pos) {
  const Node* container = pos.parent();
  if (container->content_size() == 0) return false;
  i32 child_idx = pos.index();
  if (pos.text_offset() > 0) {
    const MarkSet* ms = container->child(child_idx)->marks;
    for (u32 i = 0; i < set_count(ms); i++)
      if ((*ms)[i]->type->code) return true;
    return false;
  }
  const Node* primary = child_idx > 0 ? container->child(child_idx - 1) : nullptr;
  const Node* adjacent = child_idx < container->child_count() ? container->child(child_idx) : nullptr;
  if (!primary) {
    primary = adjacent;
    adjacent = nullptr;
  }
  const MarkSet* ms = primary->marks;
  for (u32 i = 0; i < set_count(ms); i++) {
    const Mark* entry = (*ms)[i];
    if (!entry->type->code) continue;
    if (entry->type->inclusive || (adjacent && is_in_set(entry, adjacent->marks))) return true;
  }
  return false;
}

static RulePlanner builtin_planner(InputRuleHandler handler) {
  if (handler == planned_handler<plan_replacement>) return plan_replacement;
  if (handler == planned_handler<plan_wrap>) return plan_wrap;
  if (handler == planned_handler<plan_retype>) return plan_retype;
  if (handler == planned_handler<plan_mark>) return plan_mark;
  return nullptr;
}

// What the rules see for one keystroke: the textblock, the window text, the code context.
struct RuleContext {
  static constexpr i32 kStackWindow = kRuleWindow + 64;
  const EditorState& state;
  i32 from, to;
  Str typed;
  ResolvedPos pos;     // at from
  const Node* block;   // the textblock typed into
  char stack_buf[kStackWindow];
  String overflow;     // fallback when before + typed exceeds stack_buf
  Str window;          // text without a UTF-8 sequence cut at its start
  i8 code_mark = -1;   // whether from is inside a code mark; -1 until asked

  RuleContext(const EditorState& s, i32 f, i32 t, Str typed_text)
      : state(s), from(f), to(t), typed(typed_text), pos(resolve(s.doc.get(), f)), block(pos.parent()) {}

  // Fills window on stack_buf without heap allocation in the common case.
  void read_window() {
    i32 lo = max(0, pos.parent_offset - kRuleWindow);
    usize before = (usize)(pos.parent_offset - lo);
    usize total = before + typed.len();
    const char* data = stack_buf;
    if (total <= (usize)kStackWindow) {
      i32 n = inline_text_into(block, lo, pos.parent_offset, stack_buf, (i32)before);
      (void)n;
      IW_ASSERT((usize)n == before);
      if (typed.len()) memcpy(stack_buf + before, typed.ptr, typed.len());
    } else {
      overflow.buf.reserve((u32)(total + 1));
      inline_text(block, lo, pos.parent_offset, overflow);
      overflow.append(typed);
      data = overflow.c_str();
    }
    usize cut = 0;
    while (cut < before && ((u8)data[cut] & 0xC0) == 0x80) cut++;
    window = Str(data + cut, total - cut);
  }

  bool in_code_mark() {
    if (code_mark < 0) code_mark = pos_has_code_mark(pos) ? 1 : 0;
    return code_mark;
  }

  // Rules say where they apply: in code blocks or not, inside code marks or not.
  bool admits(const InputRule* rule) {
    InCode where = rule->options.in_code;
    if (block->type->code ? where == InCode::No : where == InCode::Only) return false;
    return rule->options.in_code_mark || !in_code_mark();
  }
};

// The rule's change, kept until the next document or selection change so that Backspace
// (undo_input_rule) can revert it.
struct FiredRule : RcObject {
  Array<Step> steps;
  Array<NodeRef> docs;    // docs[i] is the input of steps[i]
  i32 from = 0, to = 0;   // where the typed text was going
  String typed;
  MarkSetRef marks;       // the marks at from before the rule
};

static void remember_fired_rule(const Plugin* plugin, const RuleContext& cx, Transaction& tr) {
  FiredRule* f = heap_new<FiredRule>();
  f->destroy = [](const RcObject* o) { heap_delete((FiredRule*)o); };
  f->steps.reserve(tr.steps.len);
  f->docs.reserve(tr.docs.len);
  for (u32 i = 0; i < tr.steps.len; i++) {
    f->steps.push(tr.steps[i]);
    f->docs.push(tr.docs[i]);
  }
  f->from = cx.from;
  f->to = cx.to;
  f->typed = String(cx.typed);
  f->marks = cx.pos.marks();
  tr.set_meta_obj(plugin, RcRef::adopt(f));
}

static RcRef fired_rule_apply(const Plugin* plugin, const Transaction& tr, const RcObject* value, const EditorState&,
                              const EditorState&) {
  const MetaValue* fired = tr.get_meta(plugin);
  bool untouched = !tr.doc_changed() && !tr.selection_set();
  return fired ? fired->obj : untouched ? RcRef(value) : RcRef();
}

// Fires rule when its pattern matches the window up to and including the typed text, its handler
// builds a change and the guards accept it.
static bool try_fire(const Plugin* plugin, ViewLike& view, RuleContext& cx, const InputRule* rule) {
  if (!cx.admits(rule)) return false;
  RegexMatch m;
  if (!regex_search(rule->re, cx.window, &m)) return false;
  i32 in_doc = m.end[0] - m.start[0] - (i32)cx.typed.len();  // matched bytes already in the document
  if (in_doc < 0 || inside_inline(cx.block, cx.pos.parent_offset - in_doc)) return false;
  Transaction tr;
  RulePlanner planner = builtin_planner(rule->handler);
  bool ok = planner ? run_planned(planner, rule, cx.state, cx.window, m, cx.from - in_doc, cx.from, cx.to, &tr)
                    : rule->handler(rule, cx.state, cx.window, m, cx.from - in_doc, cx.to, &tr);
  if (!ok) return false;
  if (tr.steps.len && !cx.state.config->guard(tr)) return false;
  if (rule->options.undoable) remember_fired_rule(plugin, cx, tr);
  view.dispatch(&view, tr);
  return true;
}

struct TypingRules {
  Array<InputRuleRef> refs;
  Array<const InputRule*> rules;  // refs, in order
  bool collect = false;
};

// The plugin's own rules first, then (collect) the ones other plugins contribute; the first rule
// that fires takes the keystroke.
static bool typing_rules_input(const Plugin* plugin, ViewLike& view, i32 from, i32 to, Str typed) {
  StateRef state = view.state;  // the dispatch replaces view.state
  if (view.composing || state->selection.is_multi()) return false;
  const TypingRules* own = (const TypingRules*)plugin->spec.data;
  Slice<const InputRule* const> lists[] = {own->rules.slice(), {}};
  if (own->collect) lists[1] = state->config->input_rules.slice();
  if (lists[0].empty() && lists[1].empty()) return false;
  RuleContext cx(*state, from, to, typed);
  if (!cx.block->inline_content()) return false;
  cx.read_window();
  for (Slice<const InputRule* const> list : lists)
    for (const InputRule* rule : list)
      if (try_fire(plugin, view, cx, rule)) return true;
  return false;
}

PluginRef input_rules_plugin(const InputRulesOptions& options) {
  TypingRules* own = heap_new<TypingRules>();
  for (const InputRuleRef& r : options.rules) {
    own->refs.push(r);
    own->rules.push(r.get());
  }
  own->collect = options.collect;
  PluginSpec spec{.name = "typingRules", .priority = options.priority};
  spec.state.init = [](const Plugin*, const StateInit&, const EditorState&) { return RcRef(); };
  spec.state.apply = fired_rule_apply;
  spec.props.handle_text_input = typing_rules_input;
  spec.data = own;
  spec.destroy_data = [](void* d) { heap_delete((TypingRules*)d); };
  return plugin_create(spec);
}

void OwnedRules::contribute(PluginSpec& spec, Slice<const InputRuleRef> rules) {
  for (const InputRuleRef& r : rules) {
    refs.push(r);
    ptrs.push(r.get());
  }
  spec.props.input_rules = {ptrs.data, ptrs.len};
}

void contribute_input_rules(PluginSpec& spec, Slice<const InputRuleRef> rules) {
  IW_CHECK(!spec.data && !spec.destroy_data);
  OwnedRules* owned = heap_new<OwnedRules>();
  owned->contribute(spec, rules);
  spec.data = owned;
  spec.destroy_data = [](void* d) { heap_delete((OwnedRules*)d); };
}

// ------------------------------------------------------------------------------------------
// Revert

// The rule that fired last, from the first typing-rules plugin that holds one.
static const FiredRule* last_fired_rule(const EditorState& state) {
  for (const PluginRef& p : state.config->plugins)
    if (p->spec.props.handle_text_input == typing_rules_input)
      if (const RcObject* f = state.field(p->key())) return (const FiredRule*)f;
  return nullptr;
}

// Undoes the rule's steps, last first, then puts the typed text where it was going, with the marks
// it would have had.
bool cmd::undo_input_rule(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const FiredRule* fired = last_fired_rule(state);
  if (!fired || !dispatch) return fired != nullptr;
  Transaction tr = state.tr();
  for (u32 i = fired->steps.len; i-- > 0;)
    if (!tr.step(fired->steps[i].invert(fired->docs[i].get()))) return false;
  NodeRef typed;
  if (fired->typed.len()) typed = text_node(state.schema(), fired->typed.str(), fired->marks.get());
  tr.replace_with(fired->from, fired->to, typed.get());
  (*dispatch)(tr);
  return true;
}

}  // namespace iw::model
