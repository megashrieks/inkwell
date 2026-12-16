// Trigger suggestions (port of the plugin state of inkwell-ts @inkwell/ui suggest.ts).
#include "model/plugins/suggest.h"

namespace iw::model {

namespace {

struct SuggestData {
  SuggestOptions options;
  String trigger;
  String name;
};

}  // namespace

static void suggest_state_destroy(const RcObject* o) {
  const SuggestState* s = (const SuggestState*)o;
  s->~SuggestState();
  mem_free((void*)s, sizeof(SuggestState));
}

static bool suggest_prefix_char(u32 cp) {
  return js_space(cp) || cp == '(' || cp == '[' || cp == '{' || cp == '"' || cp == '\'';
}

static bool suggest_in_code_mark(const ResolvedPos& pos) {
  MarkSetRef marks = pos.marks();
  for (u32 i = 0; i < set_count(marks.get()); i++)
    if ((*marks)[i]->type->code) return true;
  return false;
}

// Whether the text of parent's content in [from, to) contains c (no allocation: this runs for
// every change while typing).
static bool suggest_text_has(const Node* parent, i32 from, i32 to, char c) {
  bool found = false;
  parent->content().nodes_between(from, to, [&](const Node* n, i32 pos, const Node*, i32) {
    if (found || !n->is_text()) return false;
    Str t = n->text();
    i32 s = max(0, from - pos), e = min((i32)t.len(), to - pos);
    found = s < e && memchr(t.ptr + s, c, (usize)(e - s)) != nullptr;
    return false;
  });
  return found;
}

bool find_suggest_match(const EditorState& state, const SuggestOptions& o, i32* from, String* query) {
  const Selection& sel = state.selection;
  if (sel.part_count() > 1 || !sel.empty()) return false;
  const ResolvedPos& head = sel.head_pos();
  const Node* parent = head.parent();
  Str trigger = o.trigger;
  if (!trigger.len() || !parent->inline_content() || parent->type->code) return false;
  // The text before the caret: enough for the trigger, the longest query (4 bytes a character) and
  // the character before the trigger. Inline nodes are one kObjectChar each.
  i32 offset = head.parent_offset;
  i32 start = max(0, offset - o.max_query * 4 - (i32)trigger.len() - 4);
  if (!suggest_text_has(parent, start, offset, trigger[0])) return false;
  String window;
  inline_text(parent, start, offset, window);
  Str text = window.str();
  isize at = -1;
  for (isize i = (isize)text.len() - (isize)trigger.len(); i >= 0; i--) {
    if (memcmp(text.ptr + i, trigger.ptr, trigger.len()) == 0) {
      at = i;
      break;
    }
  }
  if (at < 0) return false;
  Str q = sub(text, (usize)at + trigger.len());
  if (find(q, kObjectChar) >= 0 || find(q, trigger) >= 0) return false;
  i32 chars = 0;
  bool prev_space = false;
  for (usize i = 0; i < q.len();) {
    u32 cp;
    i += utf8_decode(q.ptr + i, q.len() - i, &cp);
    bool space = js_space(cp);
    if (space && (!o.allow_spaces || chars == 0 || prev_space || cp == '\n')) return false;
    prev_space = space;
    chars++;
  }
  if (chars > o.max_query) return false;
  // The character before the trigger must be in the window.
  if (at == 0 && start > 0) return false;
  if (o.start_of_line) {
    if (at != 0 || start != 0) return false;
  } else if (at > 0) {
    isize b = at - 1;
    while (b > 0 && ((u8)text[(usize)b] & 0xC0) == 0x80) b--;
    u32 before;
    utf8_decode(text.ptr + b, (usize)(at - b), &before);
    if (!suggest_prefix_char(before)) return false;
  }
  i32 match_from = head.pos - (i32)(text.len() - (usize)at);
  if (o.allow ? !o.allow(state, match_from, head.pos, o.data) : suggest_in_code_mark(head)) return false;
  *from = match_from;
  if (query) {
    query->clear();
    query->append(q);
  }
  return true;
}

// Meta values on the plugin's key.
constexpr i64 kSuggestDismiss = 1;
constexpr i64 kSuggestClose = 2;

static RcRef make_suggest_state(bool active, i32 from, i32 to, Str query, i32 dismissed) {
  SuggestState* s = IW_NEW(mem_alloc(sizeof(SuggestState))) SuggestState();
  s->destroy = suggest_state_destroy;
  s->active = active;
  s->from = from;
  s->to = to;
  s->query.append(query);
  s->dismissed = dismissed;
  return RcRef::adopt(s);
}

static RcRef suggest_init(const Plugin* plugin, const StateInit&, const EditorState& state) {
  const SuggestData* data = (const SuggestData*)plugin->spec.data;
  i32 from = 0;
  String query;
  bool active = find_suggest_match(state, data->options, &from, &query);
  return make_suggest_state(active, from, active ? state.selection.head() : 0, query.str(), -1);
}

static RcRef suggest_apply(const Plugin* plugin, const Transaction& tr, const RcObject* value, const EditorState&, const EditorState& state) {
  const SuggestState* prev = (const SuggestState*)value;
  const MetaValue* meta = tr.get_meta(plugin->key());
  if (!tr.doc_changed() && !tr.selection_set() && !meta) return RcRef(value);
  const SuggestData* data = (const SuggestData*)plugin->spec.data;
  i32 from = 0;
  String query;
  bool active = !(meta && meta->num == kSuggestClose) && find_suggest_match(state, data->options, &from, &query);
  i32 to = active ? state.selection.head() : 0;
  i32 dismissed = prev->dismissed >= 0 ? tr.mapping.map(prev->dismissed) : -1;
  if (meta && meta->num == kSuggestDismiss && active) dismissed = from;
  if (!active || from != dismissed) dismissed = -1;
  bool same = active == prev->active && (!active || (from == prev->from && to == prev->to && query.str() == prev->query.str()));
  if (same && dismissed == prev->dismissed) return RcRef(value);
  return make_suggest_state(active, from, to, query.str(), dismissed);
}

PluginRef suggest_plugin(const SuggestOptions& options) {
  SuggestData* data = heap_new<SuggestData>();
  data->trigger.append(options.trigger);
  data->name.append(options.name);
  data->options = options;
  data->options.trigger = data->trigger.str();
  data->options.name = data->name.str();
  PluginSpec spec{.name = data->name.str(), .priority = 200, .edit_only = true};
  spec.state.init = suggest_init;
  spec.state.apply = suggest_apply;
  spec.data = data;
  spec.destroy_data = [](void* d) { heap_delete((SuggestData*)d); };
  return plugin_create(spec);
}

const SuggestState* suggest_state(const EditorState& state, const Plugin* plugin) {
  return plugin ? (const SuggestState*)state.field(plugin->key()) : nullptr;
}

namespace cmd {

bool suggest_meta(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const SuggestState* s = suggest_state(state, (const Plugin*)self.p);
  if (!s || !s->open()) return false;
  if (dispatch) {
    Transaction tr = state.tr();
    tr.set_meta(((const Plugin*)self.p)->key(), self.a);
    (*dispatch)(tr);
  }
  return true;
}

}  // namespace cmd

}  // namespace iw::model
