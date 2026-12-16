// Serialization formats: losses, codec caching, the envelope, migrations, lenient loading,
// canonical JSON (memoized per B-tree chunk) and plain text (see format.h).
#include "format/format.h"
#include "model/perf.h"
#include "model/serialize.h"

namespace iw::format {

using namespace model;

// ---------------------------------------------------------------------------------------------
// Losses

static u64 loss_key(Str type, Str reason, Str fallback) {
  u64 h = hash_bytes(type.ptr, type.len(), 0x51);
  h = hash_bytes(reason.ptr, reason.len(), h);
  return hash_bytes(fallback.ptr, fallback.len(), h);
}

static u32 loss_sum(u32 a, u32 b) { return a + b < a ? 0xFFFFFFFFu : a + b; }

// Adds n repeats of a loss; returns its entry's index.
static u32 loss_add_n(LossLog& log, Slice<const i32> path, Str type, Str reason, Str fallback, u32 n) {
  u64 h = loss_key(type, reason, fallback);
  u32* at = log.index.find(h);
  if (at) {
    for (u32 i = *at; i < log.list.len; i++) {
      Loss& l = log.list[i];
      if (l.type.str() == type && l.reason.str() == reason && l.fallback.str() == fallback) {
        l.count = loss_sum(l.count, n);
        return i;
      }
    }
  }
  bool known = at != nullptr;
  Loss& l = log.list.emplace();
  l.path.append(path.data, (u32)path.len);
  l.type.append(type);
  l.reason.append(reason);
  l.fallback.append(fallback);
  l.count = n;
  if (!known) log.index.set(h, log.list.len - 1);
  return log.list.len - 1;
}

void LossLog::add(Slice<const i32> path, Str type, Str reason, Str fallback) { loss_add_n(*this, path, type, reason, fallback, 1); }

void LossLog::add_all(const LossLog& other) {
  for (const Loss& l : other.list) loss_add_n(*this, l.path.slice(), l.type.str(), l.reason.str(), l.fallback.str(), l.count);
}

// ---------------------------------------------------------------------------------------------
// UTF-8

// Length of the valid sequence at p (p[0] >= 0x80), 0 when invalid or truncated.
static IW_INLINE u32 format_utf8_len(const u8* p, const u8* end) {
  u8 c = p[0];
  usize avail = (usize)(end - p);
  if (c >= 0xC2 && c <= 0xDF) return avail >= 2 && (p[1] & 0xC0) == 0x80 ? 2 : 0;
  if (c >= 0xE0 && c <= 0xEF) {
    if (avail < 3 || (p[2] & 0xC0) != 0x80) return 0;
    u8 lo = c == 0xE0 ? 0xA0 : 0x80, hi = c == 0xED ? 0x9F : 0xBF;
    return p[1] >= lo && p[1] <= hi ? 3 : 0;
  }
  if (c >= 0xF0 && c <= 0xF4) {
    if (avail < 4 || (p[2] & 0xC0) != 0x80 || (p[3] & 0xC0) != 0x80) return 0;
    u8 lo = c == 0xF0 ? 0x90 : 0x80, hi = c == 0xF4 ? 0x8F : 0xBF;
    return p[1] >= lo && p[1] <= hi ? 4 : 0;
  }
  return 0;
}

// Bytes of the valid prefix of [p, end).
static usize format_utf8_valid_prefix(const u8* p, const u8* end) {
  const u8* start = p;
  for (;;) {
    while (end - p >= 8) {
      u64 v;
      memcpy(&v, p, 8);
      if (v & 0x8080808080808080ull) break;
      p += 8;
    }
    while (p < end && *p < 0x80) p++;
    if (p >= end) return (usize)(p - start);
    u32 n = format_utf8_len(p, end);
    if (!n) return (usize)(p - start);
    p += n;
  }
}

bool utf8_valid(Str s) {
  const u8* p = (const u8*)s.ptr;
  return format_utf8_valid_prefix(p, p + s.len()) == s.len();
}

void utf8_scrub(String& out, Str s) {
  const u8* p = (const u8*)s.ptr;
  const u8* end = p + s.len();
  while (p < end) {
    usize n = format_utf8_valid_prefix(p, end);
    out.append(Str((const char*)p, n));
    p += n;
    if (p < end) {
      out.append("\xEF\xBF\xBD");
      p++;
    }
  }
}

// ---------------------------------------------------------------------------------------------
// Placeholders

bool is_unknown(const Node* node) {
  Str name = node->type->name;
  return name == kUnknownBlock || name == kUnknownInline;
}

bool is_unknown_mark(const Mark* mark) { return mark->type->name == kUnknownMark; }

// ---------------------------------------------------------------------------------------------
// Large mark sets

// add_to_set(mark, set) keeps set when mark is in it or a type in it excludes mark's type (and is
// not excluded by it); otherwise it drops the marks whose types mark's type excludes and inserts
// mark after the marks of lower or equal rank. Types are compared by rank, so this keeps the marks
// of each rank in order and checks each present rank once per mark.
void MarkSetBuilder::add(const Mark* mark) {
  const MarkType* t = mark->type;
  u32 rank = (u32)t->rank;
  if (by_rank.len <= rank) {
    by_rank.resize(rank + 1);
    generation.resize(rank + 1);
  }
  if (const u32* g = members.find(mark); g && *g == generation[rank] && by_rank[rank].len) return;
  for (u32 r : present) {
    const MarkType* u = by_rank[r][0]->type;
    if (!t->excludes(u) && u->excludes(t)) return;
  }
  for (u32 i = 0; i < present.len;) {
    u32 r = present[i];
    if (t->excludes(by_rank[r][0]->type)) {
      by_rank[r].clear();
      generation[r]++;
      present.remove_swap(i);
    } else {
      i++;
    }
  }
  if (!by_rank[rank].len) present.push(rank);
  by_rank[rank].push(mark);
  members.set(mark, generation[rank]);
  keep.push(MarkRef(mark));
}

MarkSetRef MarkSetBuilder::finish() {
  for (u32 i = 1; i < present.len; i++)
    for (u32 j = i; j > 0 && present[j - 1] > present[j]; j--) swap(present[j - 1], present[j]);
  Array<const Mark*> all;
  for (u32 r : present) all.append(by_rank[r].data, by_rank[r].len);
  MarkSetRef set = mark_set_from(all.slice());
  for (u32 r : present) by_rank[r].clear();
  present.clear();
  members.clear();
  keep.clear();
  return set;
}

static u32 placeholder_version(const Value& v) {
  f64 n = v.number_or(1);
  return n >= 1 && n < 4294967296.0 ? (u32)n : 1;
}

// ---------------------------------------------------------------------------------------------
// Versions and migrations

void type_versions(const Schema* schema, Array<TypeVersion>& out) {
  for (const NodeType* t : schema->nodes)
    if (t->version != 1) out.push({t->name, t->version});
  for (const MarkType* t : schema->marks)
    if (t->version != 1) out.push({t->name, t->version});
}

u32 saved_version(Slice<const TypeVersion> saved, Str name) {
  for (const TypeVersion& v : saved)
    if (v.name == name) return v.version;
  return 1;
}

SavedVersions::SavedVersions(Slice<const TypeVersion> saved) {
  for (const TypeVersion& v : saved) {
    bool added = false;
    u32& at = first.get_or_add(v.name, &added);
    if (added) at = v.version;
  }
}

u32 SavedVersions::get(Str name) const {
  const u32* v = first.find(name);
  return v ? *v : 1;
}

void read_versions(const json::Value& types, Array<TypeVersion>& out) {
  for (const json::Member& m : types.object()) {
    f64 n = m.value.number_or(-1);
    if (n >= 0 && n < 4294967296.0 && n == floor(n)) out.push({m.key, (u32)n});
  }
}

void dedupe_versions(VersionLog& log) {
  u32 n = 0;
  for (u32 i = 0; i < log.len; i++) {
    bool seen = false;
    for (u32 j = 0; j < n && !seen; j++) {
      if (log[j].name == log[i].name) {
        log[j].version = log[i].version;
        seen = true;
      }
    }
    if (!seen) log[n++] = log[i];
  }
  log.resize(n);
}

bool needs_upgrade(const Schema* schema, Slice<const TypeVersion> saved) {
  SavedVersions versions(saved);
  for (const NodeType* t : schema->nodes)
    if (t->version != 1 && t->migrate && t->version > versions.get(t->name)) return true;
  for (const MarkType* t : schema->marks)
    if (t->version != 1 && t->migrate && t->version > versions.get(t->name)) return true;
  return false;
}

// Same JSON value (the same parsed or built object, not deep equality).
static bool format_same_value(const json::Value& a, const json::Value& b) {
  if (a.type != b.type || a.len != b.len) return false;
  switch (a.type) {
    case json::Type::Null: return true;
    case json::Type::Bool: return a.boolean == b.boolean;
    case json::Type::Number: return a.num == b.num;
    case json::Type::String: return a.str == b.str;
    case json::Type::Array: return a.items == b.items;
    case json::Type::Object: return a.members == b.members;
  }
  return false;
}

// A copy of object o with the member named key replaced by value (added when missing).
static json::Value format_with_member(const json::Value& o, Str key, const json::Value& value, Arena& arena) {
  Array<json::Member> members;
  bool found = false;
  for (const json::Member& m : o.object()) {
    if (!found && m.key == key) {
      members.push({m.key, value});
      found = true;
    } else {
      members.push(m);
    }
  }
  if (!found) members.push({key, value});
  return json::make_object(arena, members.slice());
}


namespace {

// Lists at least this long that many nodes may share (the binary format's mark sets and attribute
// dictionaries) are converted once and the result reused.
constexpr u32 kFormatShareMin = 8;

struct FormatUpgrader {
  const Schema* schema;
  SavedVersions saved;
  Arena& arena;
  HashMap<const json::Value*, json::Value> shared_marks;

  FormatUpgrader(const Schema* s, Slice<const TypeVersion> v, Arena& a) : schema(s), saved(v), arena(a) {}

  json::Value marks(const json::Value& list) {
    if (list.len < kFormatShareMin) return convert_marks(list);
    bool added = false;
    json::Value& slot = shared_marks.get_or_add(list.items, &added);
    if (added) slot = convert_marks(list);
    return slot;
  }

  json::Value convert_marks(const json::Value& list) {
    Array<json::Value> out;
    bool changed = false;
    for (const json::Value& mark : list.array()) {
      Str name = mark.find("type").string();
      const MarkType* type = mark.find("type").is_string() ? schema->mark_type(name) : nullptr;
      u32 from = saved.get(name);
      if (type && type->migrate && type->version > from) {
        changed = true;
        json::Value next;
        if (type->migrate(mark, from, arena, &next)) out.push(next);
      } else {
        out.push(mark);
      }
    }
    return changed ? json::make_array(arena, out.slice()) : list;
  }

  void node(const json::Value& node, Array<json::Value>& out) {
    Array<json::Value> list;
    const json::Value& type_name = node.find("type");
    const NodeType* type = type_name.is_string() ? schema->node_type(type_name.string()) : nullptr;
    u32 from = saved.get(type_name.string());
    if (type && type->migrate && type->version > from) type->migrate(node, from, arena, list);
    else list.push(node);
    for (const json::Value& n : list) {
      if (!n.is_object()) {
        out.push(n);
        continue;
      }
      json::Value copy = n;
      const json::Value& content = n.find("content");
      if (content.is_array()) {
        Array<json::Value> kids;
        for (const json::Value& c : content.array()) this->node(c, kids);
        bool changed = kids.len != content.len;
        for (u32 i = 0; i < kids.len && !changed; i++) changed = !format_same_value(kids[i], content.items[i]);
        if (changed) copy = format_with_member(copy, "content", json::make_array(arena, kids.slice()), arena);
      }
      const json::Value& marks = n.find("marks");
      if (marks.is_array()) {
        json::Value next = this->marks(marks);
        if (!format_same_value(next, marks)) copy = format_with_member(copy, "marks", next, arena);
      }
      out.push(copy);
    }
  }
};

}  // namespace

json::Value upgrade_json(const Schema* schema, const json::Value& json, Slice<const TypeVersion> saved, Arena& arena) {
  if (!needs_upgrade(schema, saved)) return json;
  FormatUpgrader up(schema, saved, arena);
  Array<json::Value> result;
  up.node(json, result);
  if (result.len == 1) return result[0];
  json::Member members[] = {{"type", json::make_string(arena, schema->top_node_type->name)},
                            {"content", json::make_array(arena, result.slice())}};
  return json::make_object(arena, {members, 2});
}

// ---------------------------------------------------------------------------------------------
// Content repair

const MarkFit::Entry& MarkFit::entry(const NodeType* type, const MarkSet* set) {
  if (by_type.len <= type->index) by_type.resize(type->index + 1u);
  HashMap<const MarkSet*, Entry>& map = by_type[type->index];
  if (const Entry* hit = map.find(set)) return *hit;
  Entry e;
  e.set = MarkSetRef(set);
  e.all = type->allows_marks(set);
  e.allowed = e.all ? MarkSetRef(set) : type->allowed_marks(set);
  if (!e.all) {
    for (u32 i = 0; i < set->count; i++) {
      const MarkType* t = (*set)[i]->type;
      if (type->allows_mark_type(t)) continue;
      // Marks of a type are adjacent (sets are sorted by rank).
      if (e.dropped.len && e.dropped.last().type == t) e.dropped.last().count++;
      else e.dropped.push({t, 1});
    }
  }
  map.set(set, move(e));
  return *map.find(set);
}

bool MarkFit::valid_content(const NodeType* type, const Fragment& content) {
  const ContentMatch* result = type->content_match->match_fragment(content);
  if (!result || !result->valid_end) return false;
  if (type->all_marks) return true;
  for (i32 i = 0, n = content.child_count(); i < n; i++) {
    const MarkSet* set = content.child(i)->marks;
    if (set && !entry(type, set).all) return false;
  }
  return true;
}

static NodeRef format_strip_marks(const NodeType* parent, const Node* child, LossLog* losses, Slice<const i32> path, MarkFit* fit) {
  if (!child->marks) return NodeRef(child);
  if (fit) {
    const MarkFit::Entry& e = fit->entry(parent, child->marks);
    if (e.all) return NodeRef(child);
    if (losses) {
      String reason("Mark not allowed in ");
      reason.append(parent->name);
      for (const MarkFit::Dropped& d : e.dropped) loss_add_n(*losses, path, d.type->name, reason.str(), Str(), d.count);
    }
    return child->mark(e.allowed.get());
  }
  if (parent->allows_marks(child->marks)) return NodeRef(child);
  for (u32 i = 0; i < child->marks->count; i++) {
    const Mark* m = (*child->marks)[i];
    if (parent->allows_mark_type(m->type)) continue;
    if (losses) {
      String reason("Mark not allowed in ");
      reason.append(parent->name);
      losses->add(path, m->type->name, reason.str());
    }
  }
  MarkSetRef allowed = parent->allowed_marks(child->marks);
  return child->mark(allowed.get());
}

bool fit_content(const NodeType* type, Slice<const Node* const> children, Fragment* out, LossLog* losses, Slice<const i32> path, MarkFit* fit) {
  Fragment frag = Fragment::from_array(children);
  if (fit ? fit->valid_content(type, frag) : type->valid_content(frag)) {
    *out = move(frag);
    return true;
  }
  if (type->is_leaf) {
    if (losses && frag.child_count()) losses->add(path, type->name, "Content on a leaf node");
    *out = Fragment();
    return true;
  }
  Array<NodeRef> result;
  const ContentMatch* match = type->content_match;
  i32 n = frag.child_count();
  for (i32 i = 0; i < n;) {
    NodeRef child = format_strip_marks(type, frag.child(i), losses, path, fit);
    if (const ContentMatch* next = match->match_type(child->type)) {
      result.push(move(child));
      match = next;
      i++;
      continue;
    }
    // Required nodes in front of it.
    Fragment one = Fragment::from_node(child.get());
    Fragment fill;
    if (match->fill_before(one, false, &fill)) {
      const ContentMatch* after = match->match_fragment(fill);
      const ContentMatch* next = after ? after->match_type(child->type) : nullptr;
      if (next) {
        fill.for_each([&](const Node* f, i32, i32) { result.push(NodeRef(f)); });
        result.push(move(child));
        match = next;
        i++;
        continue;
      }
    }
    // A wrapper around the run of children that fit in it (inline content in a paragraph).
    TypeList wrap;
    if (match->find_wrapping(child->type, &wrap) && wrap.count > 0) {
      const NodeType* inner = wrap[wrap.count - 1];
      const ContentMatch* im = inner->content_match;
      Array<NodeRef> run;
      i32 j = i;
      while (j < n) {
        NodeRef c = format_strip_marks(inner, frag.child(j), losses, path, fit);
        const ContentMatch* next = im->match_type(c->type);
        if (!next) break;
        run.push(move(c));
        im = next;
        j++;
      }
      if (run.len) {
        Fragment rf = Fragment::from_array(Slice<const Node* const>((const Node* const*)run.data, run.len));
        NodeRef w = inner->create_and_fill(nullptr, &rf);
        for (i32 k = wrap.count - 2; w && k >= 0; k--) {
          Fragment f = Fragment::from_node(w.get());
          w = wrap[k]->create_and_fill(nullptr, &f);
        }
        const ContentMatch* next = w ? match->match_type(w->type) : nullptr;
        if (next) {
          result.push(move(w));
          match = next;
          i = j;
          continue;
        }
      }
    }
    if (losses) losses->add(path, child->type->name, "Invalid content");
    i++;
  }
  Fragment body = Fragment::from_array(Slice<const Node* const>((const Node* const*)result.data, result.len));
  if (!match->valid_end) {
    Fragment end;
    if (!match->fill_before(Fragment(), true, &end)) return false;
    body = body.append(end);
  }
  if (!(fit ? fit->valid_content(type, body) : type->valid_content(body))) return false;
  *out = move(body);
  return true;
}

// ---------------------------------------------------------------------------------------------
// Lenient loading

namespace {

// Node levels a document may have; deeper content is dropped (the model recurses on depth).
constexpr u32 kFormatMaxDepth = 400;

const json::Value* format_member(const json::Value& o, Str key) {
  for (const json::Member& m : o.object())
    if (m.key == key) return &m.value;
  return nullptr;
}

bool format_value_ok(const AttrDef& def, const Value& v) { return def.validate == 0 || (def.validate & (1u << (u32)v.kind)) != 0; }

// Steps the lenient loader spends adding the losses of reused shared conversions again.
static u32 loss_replay_counter() {
  static u32 id = perf_counter_id("format.loss_replay");
  return id;
}

// A loss entry and how many times a shared conversion added it, or (in refs) a reused conversion
// and how many times this one reused it.
struct LossRecord {
  u32 index;
  u32 count;
};

// The losses of a shared conversion, which every reuse adds again. A reuse only counts (uses, and
// a ref in the conversions in progress); DocLoader::finish adds the counts once per record.
struct LossReplay {
  u64 uses = 0;
  Array<LossRecord> records;
  Array<LossRecord> refs;  // index: an older LossReplay
};

static u64 loss_mul(u64 a, u64 b) { return a && b > 0xFFFFFFFFFFFFFFFFull / a ? 0xFFFFFFFFFFFFFFFFull : a * b; }
static u64 loss_add64(u64 a, u64 b) { return a + b < a ? 0xFFFFFFFFFFFFFFFFull : a + b; }

struct DocLoader {
  const Schema* schema;
  SavedVersions saved;
  LossLog* losses;
  Array<i32> path;
  u32 depth = 0;
  const NodeType* unknown_block = nullptr;
  const NodeType* unknown_inline = nullptr;
  const MarkType* unknown_mark = nullptr;
  HashMap<Str, const NodeType*> nodes;
  HashMap<Str, const MarkType*> marks_by_name;
  MarkSetBuilder builder;
  MarkFit fit;

  // Shared JSON (see load_doc_json): conversions by the address of the array's items or the
  // object's members, with the losses each added (replay: an index in replays, or ~0u for none),
  // which a reuse adds again.
  bool shared = false;
  struct SharedValue {
    json::Type type;
    u32 len;
    Value value;
  };
  struct SharedMarks {
    u32 len;
    MarkSetRef set;
    u32 replay;
  };
  struct SharedAttrs {
    const void* type;
    u32 len;
    bool ok;
    AttrsRef attrs;
    u32 replay;
  };
  HashMap<const void*, SharedValue> shared_values;
  HashMap<const json::Value*, SharedMarks> shared_marks;
  HashMap<const json::Member*, SharedAttrs> shared_attrs;
  Array<LossReplay> replays;          // a conversion's comes after those it reuses
  Array<LossReplay*> recording;       // the conversions in progress

  DocLoader(const Schema* s, Slice<const TypeVersion> v, LossLog* log) : schema(s), saved(v), losses(log) {
    for (const NodeType* t : s->nodes) nodes.set(t->name, t);
    for (const MarkType* t : s->marks) marks_by_name.set(t->name, t);
    const NodeType* const* b = nodes.find(kUnknownBlock);
    const NodeType* const* in = nodes.find(kUnknownInline);
    const MarkType* const* m = marks_by_name.find(kUnknownMark);
    unknown_block = b ? *b : nullptr;
    unknown_inline = in ? *in : nullptr;
    unknown_mark = m ? *m : nullptr;
  }

  static void record_in(Array<LossRecord>& list, u32 index) {
    if (list.len && list.last().index == index) list.last().count = loss_sum(list.last().count, 1);
    else list.push({index, 1});
  }
  void record(u32 index) {
    for (LossReplay* r : recording) record_in(r->records, index);
  }
  void loss(Str type, Str reason, Str fallback = Str()) {
    u32 i = loss_add_n(*losses, path.slice(), type, reason, fallback, 1);
    if (recording.len) record(i);
  }
  // Counts a reuse of a conversion; finish adds its losses.
  void replay(u32 id) {
    if (id == ~0u) return;
    perf_add(loss_replay_counter());
    replays[id].uses++;
    for (LossReplay* r : recording) record_in(r->refs, id);
  }
  // Keeps the losses a conversion added (it is no longer recorded) for its reuses.
  u32 keep(LossReplay& r) {
    if (!r.records.len && !r.refs.len) return ~0u;
    LossReplay& kept = replays.emplace();
    kept.records = move(r.records);
    kept.refs = move(r.refs);
    return replays.len - 1;
  }
  // Adds the losses of every reuse: newest first, so a conversion's uses are complete (its own and
  // those of the conversions that reused it) before they pass to the ones it reused. Each record
  // and ref is visited once.
  void finish() {
    for (u32 i = replays.len; i-- > 0;) {
      LossReplay& r = replays[i];
      if (!r.uses) continue;
      for (const LossRecord& ref : r.refs) {
        perf_add(loss_replay_counter());
        replays[ref.index].uses = loss_add64(replays[ref.index].uses, loss_mul(r.uses, ref.count));
      }
      for (const LossRecord& rec : r.records) {
        perf_add(loss_replay_counter());
        u64 n = loss_mul(r.uses, rec.count);
        Loss& l = losses->list[rec.index];
        l.count = loss_sum(l.count, n > 0xFFFFFFFFu ? 0xFFFFFFFFu : (u32)n);
      }
    }
    replays.clear();
  }

  Value value(const json::Value& v) {
    if (!shared || (v.type != json::Type::Array && v.type != json::Type::Object) || !v.len) return value_from_json(v);
    const void* key = v.type == json::Type::Array ? (const void*)v.items : (const void*)v.members;
    if (const SharedValue* hit = shared_values.find(key); hit && hit->type == v.type && hit->len == v.len) return hit->value;
    Value out;
    if (v.type == json::Type::Array) {
      Array<Value> items;
      items.reserve(v.len);
      for (const json::Value& item : v.array()) items.push(value(item));
      out = Value::array(items.slice());
    } else {
      out = object_value(v, Str());
    }
    shared_values.set(key, SharedValue{v.type, v.len, out});
    return out;
  }
  // Object o as a value, without the member named skip (as value_from_json converts it).
  Value object_value(const json::Value& o, Str skip) {
    Array<ValueMember> members;
    members.reserve(o.len);
    for (const json::Member& m : o.object())
      if (!skip.len() || m.key != skip) members.push({Value::string(m.key), value(m.value)});
    value_members_unique(members);
    return Value::object(members.slice());
  }
  // The payload an inline placeholder keeps: o without its marks, which the placeholder node
  // carries (and the writer puts back), so saving and loading it again gives the same placeholder.
  Value inline_payload(const json::Value& o) {
    if (!o.is_object() || !format_member(o, "marks")) return value(o);
    return object_value(o, "marks");
  }

  // Attributes from given (an object, absent or malformed). False when a required one is missing
  // or invalid without a default.
  template<typename T> bool attrs(const T* type, const json::Value& given, Str name, AttrsRef* out) {
    if (!shared || !given.is_object() || !given.len) return convert_attrs(type, given, name, out);
    const SharedAttrs* hit = shared_attrs.find(given.members);
    if (hit && hit->type == type && hit->len == given.len) {
      replay(hit->replay);
      *out = hit->attrs;
      return hit->ok;
    }
    SharedAttrs entry{type, given.len, false, AttrsRef(), ~0u};
    LossReplay r;
    recording.push(&r);
    entry.ok = convert_attrs(type, given, name, &entry.attrs);
    recording.pop();
    entry.replay = keep(r);
    *out = entry.attrs;
    bool ok = entry.ok;
    shared_attrs.set(given.members, move(entry));
    return ok;
  }

  template<typename T> bool convert_attrs(const T* type, const json::Value& given, Str name, AttrsRef* out) {
    Slice<const AttrDef> defs = type->attrs;
    bool object = given.is_object();
    if (!given.is_null() && !object) loss(name, "Malformed attributes", "default");
    if (object) {
      for (const json::Member& m : given.object()) {
        bool known = false;
        for (const AttrDef& d : defs) known = known || d.name == m.key;
        if (known) continue;
        String reason("Unsupported attribute ");
        reason.append(m.key);
        loss(name, reason.str());
      }
    }
    *out = AttrsRef();
    if (!defs.len) return true;
    Array<AttrInit> init;
    init.reserve((u32)defs.len);
    bool all_default = type->default_attrs != nullptr;
    for (const AttrDef& d : defs) {
      const json::Value* v = object ? format_member(given, d.name) : nullptr;
      if (!v) {
        if (!d.has_default) return false;
        init.push({d.name, d.default_value});
        continue;
      }
      Value value = this->value(*v);
      if (!format_value_ok(d, value)) {
        if (!d.has_default) return false;
        String reason("Invalid value for attribute ");
        reason.append(d.name);
        loss(name, reason.str(), "default");
        value = d.default_value;
      }
      if (all_default && (!d.has_default || value != d.default_value)) all_default = false;
      init.push({d.name, move(value)});
    }
    if (all_default) {
      *out = AttrsRef(type->default_attrs);
      return true;
    }
    const char* err = nullptr;
    *out = type->compute_attrs(init.slice(), &err);
    return *out ? true : false;
  }

  MarkSetRef marks(const json::Value& list) {
    if (!list.is_array()) {
      loss("?", "Malformed marks");
      return MarkSetRef();
    }
    if (!shared || !list.len) return convert_marks(list);
    const SharedMarks* hit = shared_marks.find(list.items);
    if (hit && hit->len == list.len) {
      replay(hit->replay);
      return hit->set;
    }
    SharedMarks entry{list.len, MarkSetRef(), ~0u};
    LossReplay r;
    recording.push(&r);
    entry.set = convert_marks(list);
    recording.pop();
    entry.replay = keep(r);
    MarkSetRef set = entry.set;
    shared_marks.set(list.items, move(entry));
    return set;
  }

  MarkSetRef convert_marks(const json::Value& list) {
    // Large sets (placeholders stack without limit) are built in linear time.
    bool large = list.len >= kFormatShareMin;
    MarkSetRef set;
    for (const json::Value& m : list.array()) {
      const json::Value& t = m.find("type");
      if (!m.is_object() || !t.is_string()) {
        loss("?", "Malformed mark");
        continue;
      }
      Str name = t.string();
      const MarkType* const* found = marks_by_name.find(name);
      const MarkType* type = found ? *found : nullptr;
      MarkRef mark;
      if (type && type != unknown_mark) {
        AttrsRef a;
        if (attrs(type, m.find("attrs"), name, &a)) mark = type->create(a.get());
      } else if (type) {
        const json::Value& payload = m.find("attrs").find("json");
        if (payload.is_object() && payload.find("type").is_string()) {
          mark = unknown_mark_for(value(payload), placeholder_version_of(m.find("attrs").find("version")));
        } else {
          loss(type->name, "Placeholder without content");
          continue;
        }
      }
      if (!mark) {
        if (unknown_mark) {
          loss(name, type ? Str("Invalid attributes") : Str("Unknown mark type"), "placeholder");
          mark = unknown_mark_for(value(m), saved.get(name));
        }
        if (!mark) {
          if (!unknown_mark) loss(name, type ? Str("Invalid attributes") : Str("Unknown mark type"));
          continue;
        }
      }
      if (large) builder.add(mark.get());
      else set = add_to_set(mark.get(), set.get());
    }
    return large ? builder.finish() : set;
  }

  static u32 placeholder_version_of(const json::Value& v) {
    f64 n = v.number_or(1);
    return n >= 1 && n < 4294967296.0 ? (u32)n : 1;
  }

  MarkRef unknown_mark_for(Value json, u32 version) {
    AttrInit init[] = {{"json", move(json)}, {"version", Value(version)}};
    const char* err = nullptr;
    AttrsRef a = unknown_mark->compute_attrs({init, 2}, &err);
    if (!a) return MarkRef();
    return unknown_mark->create(a.get());
  }

  NodeRef unknown_node(bool inline_parent, Value json, u32 version, const MarkSet* marks) {
    const NodeType* type = inline_parent ? unknown_inline : unknown_block;
    if (!type) return NodeRef();
    AttrInit init[] = {{"json", move(json)}, {"version", Value(version)}};
    const char* err = nullptr;
    AttrsRef a = type->compute_attrs({init, 2}, &err);
    if (!a) return NodeRef();
    return type->create(a.get(), nullptr, marks);
  }

  NodeRef placeholder(const json::Value& v, Str name, bool inline_parent, const MarkSet* marks, Str reason) {
    NodeRef n = unknown_node(inline_parent, inline_parent ? inline_payload(v) : value(v), saved.get(name), inline_parent ? marks : nullptr);
    if (!n) {
      loss(name, reason);
      return NodeRef();
    }
    loss(name, reason, "placeholder");
    return n;
  }

  // Placeholders saved by an earlier session (or pasted HTML) keep their payload. The kind
  // follows the context, so a block placeholder in inline content becomes an inline one.
  NodeRef restore(const NodeType* type, const json::Value& v, bool inline_parent, const MarkSet* marks) {
    const json::Value& attrs = v.find("attrs");
    const json::Value& payload = attrs.find("json");
    if (!payload.is_object() || !payload.find("type").is_string()) {
      loss(type->name, "Placeholder without content");
      return NodeRef();
    }
    NodeRef n = unknown_node(inline_parent, inline_parent ? inline_payload(payload) : value(payload), placeholder_version_of(attrs.find("version")), marks);
    if (!n) loss(type->name, "Placeholder without content");
    return n;
  }

  NodeRef text(Str s, const MarkSet* marks) {
    if (utf8_valid(s)) return text_node(schema, s, marks);
    String clean;
    utf8_scrub(clean, s);
    return text_node(schema, clean.str(), marks);
  }

  NodeRef node(const json::Value& v, bool inline_parent) {
    const json::Value& type_name = v.find("type");
    if (!v.is_object() || !type_name.is_string()) {
      loss("?", "Malformed node");
      return NodeRef();
    }
    Str name = type_name.string();
    MarkSetRef marks;
    const json::Value& marks_json = v.find("marks");
    if (!marks_json.is_null()) marks = this->marks(marks_json);
    if (name == Str("text")) {
      const json::Value& t = v.find("text");
      if (!t.is_string()) {
        loss("text", "Text node without text");
        return NodeRef();
      }
      if (!t.len || t.len >= 0x7FFFFFFF) return NodeRef();
      return text(t.string(), marks.get());
    }
    const NodeType* const* found = nodes.find(name);
    const NodeType* type = found ? *found : nullptr;
    if (!type || type->is_text) return placeholder(v, name, inline_parent, marks.get(), "Unknown node type");
    if (type == unknown_block || type == unknown_inline) return restore(type, v, inline_parent, marks.get());
    AttrsRef a;
    if (!attrs(type, v.find("attrs"), name, &a))
      return placeholder(v, name, inline_parent, marks.get(), "Invalid attributes");
    Fragment content;
    const json::Value& c = v.find("content");
    Array<NodeRef> kids;
    if (!c.is_null()) {
      if (!c.is_array()) {
        loss(name, "Malformed content");
      } else if (type->is_leaf) {
        if (c.len) loss(name, "Content on a leaf node");
      } else if (depth >= kFormatMaxDepth) {
        if (c.len) loss(name, "Too deeply nested");
      } else {
        depth++;
        kids.reserve(c.len);
        for (u32 i = 0; i < c.len; i++) {
          path.push((i32)i);
          NodeRef k = node(c.items[i], type->inline_content);
          path.pop();
          if (k) kids.push(move(k));
        }
        depth--;
      }
    }
    if (!type->is_leaf) {
      if (!fit_content(type, Slice<const Node* const>((const Node* const*)kids.data, kids.len), &content, losses, path.slice(), &fit)) {
        loss(name, "Invalid content");
        return NodeRef();
      }
    }
    return type->create(a.get(), &content, marks.get());
  }

  NodeRef doc(const json::Value& v) {
    const NodeType* top = schema->top_node_type;
    NodeRef n = node(v, false);
    if (n && n->type == top) {
      if (n->marks) n = n->mark(nullptr);
      return n;
    }
    if (n && !n->is_inline()) {
      Fragment content;
      const Node* one = n.get();
      if (fit_content(top, Slice<const Node* const>(&one, 1), &content, losses, path.slice(), &fit) && content.child_count())
        return top->create(nullptr, &content);
    }
    const json::Value& t = v.find("type");
    loss(t.is_string() ? t.string() : Str("?"), "Not a document", "empty document");
    return top->create_and_fill();
  }
};

}  // namespace

Decoded load_doc_json(const Schema* schema, const json::Value& json, Slice<const TypeVersion> saved, bool shared) {
  Decoded d;
  Arena& arena = scratch();
  ArenaScope scope(arena);
  json::Value up = upgrade_json(schema, json, saved, arena);
  LossLog log;
  {
    DocLoader loader(schema, saved, &log);
    loader.shared = shared;
    d.doc = loader.doc(up);
    loader.finish();
  }
  if (!d.doc) d.error = "The schema cannot make an empty document";
  d.losses = move(log.list);
  return d;
}

Decoded load_envelope(const Schema* schema, const json::Value& json) {
  const json::Value& format = json.find("format");
  if (format.is_string() && format.string() == kFormatId) {
    const json::Value& v = json.find("v");
    if (!v.is_number() || v.num > kEnvelopeVersion) {
      Decoded d;
      d.error = "Unsupported inkwell document version";
      return d;
    }
    Array<TypeVersion> saved;
    read_versions(json.find("types"), saved);
    return load_doc_json(schema, json.find("doc"), saved.slice());
  }
  return load_doc_json(schema, json);
}

NodeRef load_node_json(const Schema* schema, const json::Value& json, bool inline_parent, LossLog* losses) {
  LossLog local;
  DocLoader loader(schema, {}, losses ? losses : &local);
  NodeRef node = loader.node(json, inline_parent);
  loader.finish();
  return node;
}

// ---------------------------------------------------------------------------------------------
// Writing JSON

void write_value_json(String& out, const Value& v) {
  switch (v.kind) {
    case ValueKind::Null: out.append("null"); break;
    case ValueKind::Bool: out.append(v.b ? Str("true") : Str("false")); break;
    case ValueKind::Number: json::write_number(out, v.num); break;
    case ValueKind::String: json::write_string(out, v.str()); break;
    case ValueKind::Array: {
      out.append('[');
      bool first = true;
      for (const Value& item : v.items()) {
        if (!first) out.append(',');
        first = false;
        write_value_json(out, item);
      }
      out.append(']');
      break;
    }
    case ValueKind::Object: {
      out.append('{');
      bool first = true;
      for (const ValueMember& m : v.members()) {
        if (!first) out.append(',');
        first = false;
        json::write_string(out, m.key.str());
        out.append(':');
        write_value_json(out, m.value);
      }
      out.append('}');
      break;
    }
  }
}

static void format_write_attrs(String& out, Slice<const AttrDef> defs, const Attrs* attrs) {
  out.append(",\"attrs\":{");
  for (u32 i = 0; i < defs.len; i++) {
    if (i) out.append(',');
    json::write_string(out, defs[i].name);
    out.append(':');
    write_value_json(out, attrs ? (*attrs)[i] : defs[i].default_value);
  }
  out.append('}');
}

void write_mark_json(String& out, const Mark* mark, VersionLog* versions) {
  if (is_unknown_mark(mark)) {
    const Value& json = mark->attr("json");
    u32 v = placeholder_version(mark->attr("version"));
    if (versions && v != 1) versions->push({json.get("type").str(), v});
    if (json.kind == ValueKind::Object) {
      write_value_json(out, json);
    } else {
      out.append("{\"type\":");
      json::write_string(out, mark->type->name);
      out.append('}');
    }
    return;
  }
  out.append("{\"type\":");
  json::write_string(out, mark->type->name);
  if (mark->type->attrs.len) format_write_attrs(out, mark->type->attrs, mark->attrs);
  out.append('}');
}

static void format_write_marks(String& out, const MarkSet* marks, VersionLog* versions) {
  out.append(",\"marks\":[");
  for (u32 i = 0; i < marks->count; i++) {
    if (i) out.append(',');
    write_mark_json(out, (*marks)[i], versions);
  }
  out.append(']');
}

// The content a placeholder stands for; an inline one takes the marks it has now.
static void format_write_placeholder(String& out, const Node* node, VersionLog* versions) {
  const Value& json = node->attr("json");
  u32 v = placeholder_version(node->attr("version"));
  if (versions && v != 1) versions->push({json.get("type").str(), v});
  if (json.kind != ValueKind::Object) {
    out.append("{\"type\":");
    json::write_string(out, node->type->name);
    out.append('}');
    return;
  }
  if (node->is_block()) {
    write_value_json(out, json);
    return;
  }
  out.append('{');
  bool first = true;
  for (const ValueMember& m : json.members()) {
    if (m.key.str() == Str("marks")) continue;
    if (!first) out.append(',');
    first = false;
    json::write_string(out, m.key.str());
    out.append(':');
    write_value_json(out, m.value);
  }
  if (node->marks) format_write_marks(out, node->marks, versions);
  out.append('}');
}

void write_node_json(String& out, const Node* node, VersionLog* versions) {
  if (is_unknown(node)) {
    format_write_placeholder(out, node, versions);
    return;
  }
  out.append("{\"type\":");
  json::write_string(out, node->type->name);
  if (node->is_text()) {
    out.append(",\"text\":");
    json::write_string(out, node->text());
  } else {
    if (node->type->attrs.len) format_write_attrs(out, node->type->attrs, node->attrs());
    if (node->content_size()) {
      out.append(",\"content\":[");
      bool first = true;
      node->for_each([&](const Node* child, i32, i32) {
        if (!first) out.append(',');
        first = false;
        write_node_json(out, child, versions);
      });
      out.append(']');
    }
  }
  if (node->marks) format_write_marks(out, node->marks, versions);
  out.append('}');
}

void write_envelope_head(String& out, Slice<const TypeVersion> current, Slice<const TypeVersion> unknown) {
  out.append("{\"format\":\"inkwell\",\"v\":");
  json::write_number(out, kEnvelopeVersion);
  if (current.len || unknown.len) {
    // {...current, ...unknown}: an unknown name already in current keeps its place.
    Array<TypeVersion> merged;
    for (const TypeVersion& v : current) merged.push(v);
    for (const TypeVersion& v : unknown) merged.push(v);
    dedupe_versions(merged);
    out.append(",\"types\":{");
    for (u32 i = 0; i < merged.len; i++) {
      if (i) out.append(',');
      json::write_string(out, merged[i].name);
      out.append(':');
      json::write_number(out, merged[i].version);
    }
    out.append('}');
  }
  out.append(",\"doc\":");
}

json::Value value_to_dom(const Value& v, Arena& arena) {
  switch (v.kind) {
    case ValueKind::Null: return json::Value();
    case ValueKind::Bool: return json::make_bool(v.b);
    case ValueKind::Number: return json::make_number(v.num);
    case ValueKind::String: return json::make_string(arena, v.str());
    case ValueKind::Array: {
      Array<json::Value> items;
      for (const Value& item : v.items()) items.push(value_to_dom(item, arena));
      return json::make_array(arena, items.slice());
    }
    case ValueKind::Object: {
      Array<json::Member> members;
      for (const ValueMember& m : v.members()) members.push({m.key.str(), value_to_dom(m.value, arena)});
      return json::make_object(arena, members.slice());
    }
  }
  return json::Value();
}

// ---------------------------------------------------------------------------------------------
// Codec cache

namespace {

struct FormatCodecSlot {
  const Format* format;
  Codec* codec;
};

struct FormatCodecCache {
  Array<FormatCodecSlot> slots;
  ~FormatCodecCache() {
    for (FormatCodecSlot& s : slots) heap_delete(s.codec);
  }
};

const char kFormatCodecCacheKey = 0;

void format_free_codec_cache(void* p) { heap_delete((FormatCodecCache*)p); }

}  // namespace

Codec* codec_create(const Schema* schema, Slice<const void* const> contributions, const Format* format) {
  return format->create(format, FormatContext{schema, contributions});
}

Codec* codec_for(const Configuration* config, const Format* format) {
  FormatCodecCache* cache = (FormatCodecCache*)config->cached(&kFormatCodecCacheKey);
  if (!cache) {
    cache = heap_new<FormatCodecCache>();
    config->set_cached(&kFormatCodecCacheKey, cache, format_free_codec_cache);
  }
  for (const FormatCodecSlot& s : cache->slots)
    if (s.format == format) return s.codec;
  Array<const void*> contributions;
  if (format->key) config->extensions(format->key, contributions);
  Codec* codec = codec_create(config->schema.get(), Slice<const void* const>(contributions.data, contributions.len), format);
  cache->slots.push({format, codec});
  return codec;
}

Codec* codec_for(const Schema* schema, const Format* format) {
  FormatCodecCache* cache = (FormatCodecCache*)schema->cached(&kFormatCodecCacheKey);
  if (!cache) {
    cache = heap_new<FormatCodecCache>();
    schema->set_cached(&kFormatCodecCacheKey, cache, format_free_codec_cache);
  }
  for (const FormatCodecSlot& s : cache->slots)
    if (s.format == format) return s.codec;
  Codec* codec = codec_create(schema, {}, format);
  cache->slots.push({format, codec});
  return codec;
}

Encoded serialize(const EditorState& state, const Format* format, const Node* doc) {
  return codec_for(state.config.get(), format)->encode(doc ? doc : state.doc.get());
}

Decoded deserialize(const EditorState& state, const Format* format, Str data) { return codec_for(state.config.get(), format)->decode(data); }

// ---------------------------------------------------------------------------------------------
// Canonical JSON

namespace {

// Leaf chunks of at least this many positions keep their JSON between encodes.
constexpr u32 kJsonMemoMin = 1024;

struct JsonMemoEntry {
  Ref<const Chunk> chunk;
  u32 offset;
  u32 len;
  u32 vfrom;
  u32 vcount;
};

struct JsonCodec final : Codec {
  const Schema* schema = nullptr;
  const NodeType* unknown_block = nullptr;
  const NodeType* unknown_inline = nullptr;
  Array<TypeVersion> current;
  Array<String> prefix;          // per node type: {"type":"name"
  Array<String> default_attrs;   // per node type: ,"attrs":{...} of the defaults (empty: none)
  // Memo: leaf chunk -> its JSON (comma separated nodes) in store, in creation order.
  Array<JsonMemoEntry> entries;
  HashMap<const Chunk*, u32> index;
  Array<char> store;
  Array<TypeVersion> store_versions;
  usize swept_size = 0;
  VersionLog found;  // unknown versions met by the current encode

  explicit JsonCodec(const Schema* s) : schema(s) {
    type_versions(s, current);
    unknown_block = s->node_type(kUnknownBlock);
    unknown_inline = s->node_type(kUnknownInline);
    for (const NodeType* t : s->nodes) {
      String& p = prefix.emplace();
      p.append("{\"type\":");
      json::write_string(p, t->name);
      String& d = default_attrs.emplace();
      if (t->attrs.len && t->default_attrs) format_write_attrs(d, t->attrs, t->default_attrs);
    }
  }

  void node(String& out, const Node* n) {
    const NodeType* t = n->type;
    if (t == unknown_block || t == unknown_inline) {
      format_write_placeholder(out, n, &found);
      return;
    }
    out.append(prefix[t->index].str());
    if (t->is_text) {
      out.append(",\"text\":");
      json::write_string(out, n->text());
    } else {
      if (t->attrs.len) {
        if (n->attrs_ == t->default_attrs) out.append(default_attrs[t->index].str());
        else format_write_attrs(out, t->attrs, n->attrs_);
      }
      if (n->content_size()) {
        out.append(",\"content\":[");
        bool first = true;
        chunk(out, n->content_.root, first);
        out.append(']');
      }
    }
    if (n->marks) format_write_marks(out, n->marks, &found);
    out.append('}');
  }

  void chunk(String& out, const Chunk* c, bool& first) {
    if (c->height > 0) {
      for (u32 k = 0; k < c->width; k++) chunk(out, c->kids()[k], first);
      return;
    }
    if (!first) out.append(',');
    first = false;
    bool memo = c->size >= kJsonMemoMin;
    if (memo) {
      if (const u32* at = index.find(c)) {
        const JsonMemoEntry& e = entries[*at];
        out.append(Str(store.data + e.offset, e.len));
        for (u32 i = 0; i < e.vcount; i++) found.push(store_versions[e.vfrom + i]);
        return;
      }
    }
    usize start = out.len();
    u32 vstart = found.len;
    const Node* const* items = c->items();
    for (u32 i = 0; i < c->width; i++) {
      if (i) out.append(',');
      node(out, items[i]);
    }
    if (!memo) return;
    usize len = out.len() - start;
    if (store.len + len > 0xFFFFFFF0u) return;
    JsonMemoEntry& e = entries.emplace();
    e.chunk = Ref<const Chunk>(c);
    e.offset = store.len;
    e.len = (u32)len;
    store.append(out.str().ptr + start, (u32)len);
    e.vfrom = store_versions.len;
    e.vcount = found.len - vstart;
    for (u32 i = vstart; i < found.len; i++) store_versions.push(found[i]);
    index.set(c, entries.len - 1);
  }

  // Drops entries whose chunk only the memo holds (an old document version), newest first so
  // that releasing an outer chunk frees the inner ones in the same pass, then compacts.
  void sweep() {
    bool dropped = false;
    for (u32 i = entries.len; i > 0; i--) {
      JsonMemoEntry& e = entries[i - 1];
      if (e.chunk && e.chunk->rc == 1) {
        e.chunk = Ref<const Chunk>();
        dropped = true;
      }
    }
    if (!dropped) {
      swept_size = store.len;
      return;
    }
    Array<JsonMemoEntry> live;
    Array<char> bytes;
    Array<TypeVersion> versions;
    index.clear();
    for (JsonMemoEntry& e : entries) {
      if (!e.chunk) continue;
      JsonMemoEntry& n = live.emplace();
      n.chunk = move(e.chunk);
      n.offset = bytes.len;
      n.len = e.len;
      bytes.append(store.data + e.offset, e.len);
      n.vfrom = versions.len;
      n.vcount = e.vcount;
      for (u32 k = 0; k < e.vcount; k++) versions.push(store_versions[e.vfrom + k]);
      index.set(n.chunk.get(), live.len - 1);
    }
    entries = move(live);
    store = move(bytes);
    store_versions = move(versions);
    swept_size = store.len;
  }

  Encoded encode(const Node* doc) override {
    Encoded e;
    String& out = e.data;
    found.clear();
    write_envelope_head(out, current.slice(), {});
    usize head = out.len();
    node(out, doc);
    out.append('}');
    if (found.len) {
      dedupe_versions(found);
      String fixed;
      write_envelope_head(fixed, current.slice(), found.slice());
      fixed.append(sub(out.str(), head));
      out = move(fixed);
    }
    if (store.len > 2 * swept_size + (1u << 16)) sweep();
    return e;
  }

  Decoded decode(Str data) override {
    Arena& arena = scratch();
    ArenaScope scope(arena);
    json::Value v;
    if (!json::parse(data, arena, &v, nullptr, {.replace_invalid = true})) {
      Decoded d;
      d.error = "Not valid JSON";
      return d;
    }
    return load_envelope(schema, v);
  }
};

Codec* format_create_json(const Format*, const FormatContext& context) { return heap_new<JsonCodec>(context.schema); }

// ---------------------------------------------------------------------------------------------
// Plain text

struct TextCodec final : Codec {
  const Schema* schema = nullptr;
  Str separator;

  void walk(const Node* node, Array<String>& lines, LossLog& losses, Array<i32>& path) {
    node->for_each([&](const Node* child, i32, i32 i) {
      path.push(i);
      if (child->is_textblock()) {
        String& line = lines.emplace();
        child->for_each([&](const Node* in, i32, i32) {
          if (in->is_text()) {
            line.append(in->text());
          } else if (in->type == schema->linebreak_replacement) {
            line.append('\n');
          } else {
            usize before = line.len();
            if (in->type->to_text) in->type->to_text(in, line);
            if (line.len() == before) losses.add(path.slice(), in->type->name, "No plain text form");
          }
          for (u32 k = 0; k < set_count(in->marks); k++)
            losses.add(path.slice(), (*in->marks)[k]->type->name, "Marks are not kept in plain text");
        });
      } else if (child->is_leaf()) {
        String text;
        if (child->type->to_text) child->type->to_text(child, text);
        if (text.len()) lines.push(move(text));
        else losses.add(path.slice(), child->type->name, "No plain text form");
      } else {
        walk(child, lines, losses, path);
      }
      path.pop();
    });
  }

  Encoded encode(const Node* doc) override {
    Encoded e;
    LossLog losses;
    Array<String> lines;
    Array<i32> path;
    walk(doc, lines, losses, path);
    for (u32 i = 0; i < lines.len; i++) {
      if (i) e.data.append(separator);
      e.data.append(lines[i].str());
    }
    e.losses = move(losses.list);
    return e;
  }

  Decoded decode(Str data) override {
    Decoded d;
    String clean;
    if (!utf8_valid(data)) {
      utf8_scrub(clean, data);
      data = clean.str();
    }
    const NodeType* top = schema->top_node_type;
    const NodeType* block = top->content_match->default_type();
    if (!block || !block->is_textblock) {
      d.error = "Plain text needs a default textblock type";
      return d;
    }
    Array<NodeRef> blocks;
    for (usize i = 0;;) {
      isize at = find(data, separator, i);
      usize end = at < 0 ? data.len() : (usize)at;
      Str line = sub(data, i, end - i);
      if (line.len()) {
        NodeRef text = text_node(schema, line);
        const Node* one = text.get();
        Fragment fitted;
        if (!fit_content(block, Slice<const Node* const>(&one, 1), &fitted, nullptr, {})) fitted = Fragment();
        blocks.push(block->create(nullptr, &fitted));
      } else {
        blocks.push(block->create());
      }
      if (at < 0) break;
      i = end + separator.len();
    }
    Fragment content;
    if (!fit_content(top, Slice<const Node* const>((const Node* const*)blocks.data, blocks.len), &content, nullptr, {})) {
      d.error = "The schema cannot hold plain text";
      return d;
    }
    d.doc = top->create(nullptr, &content);
    return d;
  }
};

Codec* format_create_text(const Format* format, const FormatContext& context) {
  TextCodec* c = heap_new<TextCodec>();
  c->schema = context.schema;
  const TextOptions* o = (const TextOptions*)format->options;
  c->separator = o && o->block_separator.len() ? o->block_separator : Str("\n");
  return c;
}

}  // namespace

const Format kJsonFormat = {.name = "json", .create = format_create_json};
const Format kTextFormat = {.name = "text", .create = format_create_text};

}  // namespace iw::format
