// Schema: node and mark types, attributes, content expressions compiled to deterministic automata.
#include "model/model.h"

namespace iw::model {

MarkRef mark_intern(const MarkType* type, const Attrs* attrs);
Attrs* attrs_alloc(u32 count);
Value* attrs_values(Attrs* a);
bool attrs_eq(const Attrs* a, const Attrs* b);
void intern_free(InternTable& t);

// ------------------------------------------------------------------------------------------
// Content expression compiler: recursive-descent parser into scratch AST, position-set
// deterministic automaton builder with descending entry-key transition ordering, and per-state
// transition/wrapping lookup tables stored in Schema::arena.

namespace {

enum class ContentExprKind : u8 { Types, Choice, Seq, Opt, Star, Plus, Range };

struct ContentExprNode {
  ContentExprKind kind = ContentExprKind::Types;
  const NodeType** types = nullptr;
  ContentExprNode** children = nullptr;
  ContentExprNode* child = nullptr;
  u32 count = 0;
  i32 min = 0;
  i32 max = 0;
};

static constexpr u32 kMaxExprPositions = 4096;
static constexpr u32 kMaxExprNesting = 128;

static bool is_expr_ws(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

static bool is_expr_name_start(char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

static bool is_expr_name_cont(char c) {
  return is_expr_name_start(c) || (c >= '0' && c <= '9') || c == '-';
}

static bool is_expr_digit(char c) { return c >= '0' && c <= '9'; }

struct ContentExprParser {
  const Schema* schema = nullptr;
  Arena& tmp;
  Str expr;
  usize pos = 0;
  String* err = nullptr;
  bool failed = false;
  bool has_mode = false;
  bool mode_inline = false;
  u32 paren_depth = 0;

  void skip_ws() {
    while (pos < expr.len() && is_expr_ws(expr[pos])) pos++;
  }

  void fail(const char* detail) {
    if (!failed) {
      failed = true;
      if (err) err->appendf("content expression \"%.*s\": %s", (int)expr.len(), expr.ptr, detail);
    }
  }

  bool parse_number(i32* out) {
    skip_ws();
    if (pos >= expr.len() || !is_expr_digit(expr[pos])) {
      fail("expected a count after \"{\" or \",\"");
      return false;
    }
    u64 v = 0;
    while (pos < expr.len() && is_expr_digit(expr[pos])) {
      v = v * 10 + (u64)(expr[pos] - '0');
      if (v > 0x7FFFFFFFull) v = 0x7FFFFFFFull;
      pos++;
    }
    *out = (i32)v;
    return true;
  }

  ContentExprNode* parse_choice() {
    ContentExprNode* first = parse_term();
    if (failed) return nullptr;
    skip_ws();
    if (pos >= expr.len() || expr[pos] != '|') return first;
    u32 cap = 4;
    u32 len = 0;
    ContentExprNode** items = arena_array<ContentExprNode*>(tmp, cap);
    items[len++] = first;
    while (pos < expr.len() && expr[pos] == '|') {
      pos++;
      ContentExprNode* next = parse_term();
      if (failed) return nullptr;
      if (len == cap) {
        u32 ncap = cap * 2;
        ContentExprNode** nitems = arena_array<ContentExprNode*>(tmp, ncap);
        memcpy(nitems, items, len * sizeof(ContentExprNode*));
        items = nitems;
        cap = ncap;
      }
      items[len++] = next;
      skip_ws();
    }
    ContentExprNode* n = arena_new<ContentExprNode>(tmp);
    n->kind = ContentExprKind::Choice;
    n->children = items;
    n->count = len;
    return n;
  }

  ContentExprNode* parse_term() {
    u32 cap = 4;
    u32 len = 0;
    ContentExprNode** items = arena_array<ContentExprNode*>(tmp, cap);
    for (;;) {
      skip_ws();
      if (pos >= expr.len() || expr[pos] == '|' || expr[pos] == ')') break;
      ContentExprNode* item = parse_factor();
      if (failed) return nullptr;
      if (len == cap) {
        u32 ncap = cap * 2;
        ContentExprNode** nitems = arena_array<ContentExprNode*>(tmp, ncap);
        memcpy(nitems, items, len * sizeof(ContentExprNode*));
        items = nitems;
        cap = ncap;
      }
      items[len++] = item;
    }
    if (len == 0) {
      fail("expected a type or group name, or \"(\"");
      return nullptr;
    }
    if (len == 1) return items[0];
    ContentExprNode* n = arena_new<ContentExprNode>(tmp);
    n->kind = ContentExprKind::Seq;
    n->children = items;
    n->count = len;
    return n;
  }

  ContentExprNode* parse_factor() {
    ContentExprNode* node = parse_primary();
    if (failed) return nullptr;
    u32 postfix_depth = 0;
    for (;;) {
      skip_ws();
      if (pos >= expr.len()) break;
      char c = expr[pos];
      if (c == '+' || c == '*' || c == '?') {
        if (++postfix_depth > kMaxExprNesting) {
          fail("quantifier nesting is too deep");
          return nullptr;
        }
        pos++;
        ContentExprNode* w = arena_new<ContentExprNode>(tmp);
        w->kind = c == '+' ? ContentExprKind::Plus : c == '*' ? ContentExprKind::Star : ContentExprKind::Opt;
        w->child = node;
        node = w;
      } else if (c == '{') {
        if (++postfix_depth > kMaxExprNesting) {
          fail("quantifier nesting is too deep");
          return nullptr;
        }
        pos++;
        i32 lo = 0;
        if (!parse_number(&lo)) return nullptr;
        i32 hi = lo;
        skip_ws();
        if (pos < expr.len() && expr[pos] == ',') {
          pos++;
          skip_ws();
          if (pos < expr.len() && expr[pos] == '}') {
            hi = -1;
          } else {
            if (!parse_number(&hi)) return nullptr;
            skip_ws();
          }
        }
        if (pos >= expr.len() || expr[pos] != '}') {
          fail("a \"{\" range has no closing \"}\"");
          return nullptr;
        }
        pos++;
        ContentExprNode* w = arena_new<ContentExprNode>(tmp);
        w->kind = ContentExprKind::Range;
        w->child = node;
        w->min = lo;
        w->max = hi;
        node = w;
      } else {
        break;
      }
    }
    return node;
  }

  ContentExprNode* parse_primary() {
    skip_ws();
    if (pos >= expr.len()) {
      fail("expected a type or group name, or \"(\"");
      return nullptr;
    }
    if (expr[pos] == '(') {
      if (paren_depth >= kMaxExprNesting) {
        fail("parenthesis nesting is too deep");
        return nullptr;
      }
      pos++;
      paren_depth++;
      ContentExprNode* inner = parse_choice();
      paren_depth--;
      if (failed) return nullptr;
      skip_ws();
      if (pos >= expr.len() || expr[pos] != ')') {
        fail("a \"(\" has no matching \")\"");
        return nullptr;
      }
      pos++;
      return inner;
    }
    if (!is_expr_name_start(expr[pos])) {
      fail("expected a type or group name, or \"(\"");
      return nullptr;
    }
    usize start = pos;
    pos++;
    while (pos < expr.len() && is_expr_name_cont(expr[pos])) pos++;
    Str word = sub(expr, start, pos - start);

    const NodeType* exact = schema->node_type(word);
    const NodeType** resolved = nullptr;
    u32 count = 0;
    if (exact) {
      resolved = arena_array<const NodeType*>(tmp, 1);
      resolved[0] = exact;
      count = 1;
    } else {
      u32 n_nodes = schema->nodes.len;
      resolved = arena_array<const NodeType*>(tmp, n_nodes ? n_nodes : 1);
      for (const NodeType* t : schema->nodes) {
        for (Str g : t->groups) {
          if (g == word) {
            resolved[count++] = t;
            break;
          }
        }
      }
    }
    if (count == 0) {
      fail("a name matches no node type and no group");
      return nullptr;
    }
    for (u32 i = 0; i < count; i++) {
      bool is_inl = !resolved[i]->is_block;
      if (!has_mode) {
        has_mode = true;
        mode_inline = is_inl;
      } else if (mode_inline != is_inl) {
        fail("inline and block node types cannot be combined");
        return nullptr;
      }
    }
    ContentExprNode* n = arena_new<ContentExprNode>(tmp);
    n->kind = ContentExprKind::Types;
    n->types = resolved;
    n->count = count;
    return n;
  }
};

static bool count_expr_positions(const ContentExprNode* node, u64* out_count) {
  switch (node->kind) {
    case ContentExprKind::Types: {
      if (node->count > kMaxExprPositions) return false;
      *out_count = node->count;
      return true;
    }
    case ContentExprKind::Choice:
    case ContentExprKind::Seq: {
      u64 total = 0;
      for (u32 i = 0; i < node->count; i++) {
        u64 sub = 0;
        if (!count_expr_positions(node->children[i], &sub)) return false;
        if (sub > (u64)kMaxExprPositions - total) return false;
        total += sub;
      }
      *out_count = total;
      return true;
    }
    case ContentExprKind::Opt:
    case ContentExprKind::Star:
      return count_expr_positions(node->child, out_count);
    case ContentExprKind::Plus: {
      u64 sub = 0;
      if (!count_expr_positions(node->child, &sub)) return false;
      if (sub > (u64)kMaxExprPositions / 2) return false;
      *out_count = sub * 2;
      return true;
    }
    case ContentExprKind::Range: {
      u64 sub = 0;
      if (!count_expr_positions(node->child, &sub)) return false;
      u64 copies = node->max < 0
                       ? (u64)(u32)node->min + 1ull
                       : (u64)(u32)(node->max < node->min ? node->min : node->max);
      if (copies > kMaxExprPositions) return false;
      if (sub > 0 && copies > (u64)kMaxExprPositions / sub) return false;
      *out_count = copies * sub;
      return true;
    }
  }
  *out_count = 0;
  return true;
}

struct ContentPosTriple {
  bool nullable = false;
  u64* first = nullptr;
  u64* last = nullptr;
};

struct ContentDfaState {
  u64* bits = nullptr;
  bool valid_end = false;
  ContentMatch* match = nullptr;
};

struct ContentDfaBuilder {
  Schema* schema = nullptr;
  Arena& tmp;
  u32 total_pos = 0;
  u32 words = 1;
  u32 next_pos = 0;
  u32 key_counter = 0;
  const NodeType** pos_type = nullptr;
  u32* pos_key = nullptr;
  u64* pos_follow = nullptr;

  ContentDfaState* states = nullptr;
  u32 state_len = 0;
  u32 state_cap = 0;

  u64* bs_zero() { return (u64*)arena_alloc_zero(tmp, sizeof(u64) * words, alignof(u64)); }

  u64* bs_copy(const u64* src) {
    u64* dst = arena_array<u64>(tmp, words);
    memcpy(dst, src, sizeof(u64) * words);
    return dst;
  }

  void bs_set(u64* bs, u32 p) { bs[p >> 6] |= 1ull << (p & 63); }
  bool bs_test(const u64* bs, u32 p) const { return (bs[p >> 6] & (1ull << (p & 63))) != 0; }
  void bs_or(u64* dst, const u64* src) const {
    for (u32 w = 0; w < words; w++) dst[w] |= src[w];
  }
  bool bs_eq(const u64* a, const u64* b) const { return memcmp(a, b, sizeof(u64) * words) == 0; }
  u64* follow_of(u32 p) { return pos_follow + (usize)p * words; }

  ContentPosTriple combine_parts(const ContentPosTriple* parts, u32 n) {
    ContentPosTriple res;
    res.nullable = true;
    res.first = bs_zero();
    res.last = bs_zero();
    for (u32 i = 0; i < n; i++) {
      const ContentPosTriple& a = parts[i];
      for (u32 w = 0; w < words; w++) {
        u64 bits = res.last[w];
        while (bits) {
          u32 bit = (u32)__builtin_ctzll(bits);
          bits &= bits - 1;
          bs_or(follow_of((w << 6) | bit), a.first);
        }
      }
      if (res.nullable) bs_or(res.first, a.first);
      if (a.nullable) bs_or(res.last, a.last);
      else memcpy(res.last, a.last, sizeof(u64) * words);
      res.nullable = res.nullable && a.nullable;
    }
    return res;
  }

  void apply_star(ContentPosTriple& sub) {
    for (u32 w = 0; w < words; w++) {
      u64 bits = sub.last[w];
      while (bits) {
        u32 bit = (u32)__builtin_ctzll(bits);
        bits &= bits - 1;
        bs_or(follow_of((w << 6) | bit), sub.first);
      }
    }
    sub.nullable = true;
  }

  ContentPosTriple build_triple(const ContentExprNode* node, u32 entry) {
    switch (node->kind) {
      case ContentExprKind::Types: {
        ContentPosTriple res;
        res.nullable = false;
        res.first = bs_zero();
        res.last = bs_zero();
        for (u32 i = 0; i < node->count; i++) {
          u32 p = next_pos++;
          IW_ASSERT(p < total_pos);
          pos_type[p] = node->types[i];
          pos_key[p] = entry;
          bs_set(res.first, p);
          bs_set(res.last, p);
        }
        return res;
      }
      case ContentExprKind::Choice: {
        ContentPosTriple res;
        res.nullable = false;
        res.first = bs_zero();
        res.last = bs_zero();
        for (u32 i = 0; i < node->count; i++) {
          ContentPosTriple sub = build_triple(node->children[i], entry);
          res.nullable = res.nullable || sub.nullable;
          bs_or(res.first, sub.first);
          bs_or(res.last, sub.last);
        }
        return res;
      }
      case ContentExprKind::Opt: {
        ContentPosTriple sub = build_triple(node->child, entry);
        sub.nullable = true;
        return sub;
      }
      case ContentExprKind::Seq: {
        ContentPosTriple* parts = arena_array<ContentPosTriple>(tmp, node->count);
        parts[0] = build_triple(node->children[0], entry);
        for (u32 i = 1; i < node->count; i++) {
          u32 k = ++key_counter;
          parts[i] = build_triple(node->children[i], k);
        }
        return combine_parts(parts, node->count);
      }
      case ContentExprKind::Star: {
        u32 loop = ++key_counter;
        ContentPosTriple sub = build_triple(node->child, loop);
        apply_star(sub);
        return sub;
      }
      case ContentExprKind::Plus: {
        u32 loop = ++key_counter;
        ContentPosTriple parts[2];
        parts[0] = build_triple(node->child, entry);
        parts[1] = build_triple(node->child, loop);
        apply_star(parts[1]);
        return combine_parts(parts, 2);
      }
      case ContentExprKind::Range: {
        u32 min_c = (u32)node->min;
        u32 part_count = node->max < 0 ? min_c + 1 : (u32)(node->max < node->min ? node->min : node->max);
        if (part_count == 0) return {true, bs_zero(), bs_zero()};
        ContentPosTriple* parts = arena_array<ContentPosTriple>(tmp, part_count);
        u32 pn = 0;
        u32 cur = entry;
        for (u32 i = 0; i < min_c; i++) {
          u32 nxt = ++key_counter;
          parts[pn++] = build_triple(node->child, cur);
          cur = nxt;
        }
        if (node->max < 0) {
          ContentPosTriple rep = build_triple(node->child, cur);
          apply_star(rep);
          parts[pn++] = rep;
        } else {
          for (i32 i = node->min; i < node->max; i++) {
            u32 nxt = ++key_counter;
            ContentPosTriple opt = build_triple(node->child, cur);
            opt.nullable = true;
            parts[pn++] = opt;
            cur = nxt;
          }
        }
        return combine_parts(parts, pn);
      }
    }
    return {true, bs_zero(), bs_zero()};
  }

  ContentMatch* get_or_create_state(const u64* bits, bool valid_end) {
    for (u32 i = 0; i < state_len; i++) {
      if (states[i].valid_end == valid_end && bs_eq(states[i].bits, bits)) return states[i].match;
    }
    if (state_len == state_cap) {
      u32 ncap = state_cap ? state_cap * 2 : 16;
      ContentDfaState* nstates = arena_array<ContentDfaState>(tmp, ncap);
      if (state_len) memcpy(nstates, states, state_len * sizeof(ContentDfaState));
      states = nstates;
      state_cap = ncap;
    }
    ContentMatch* m = arena_new<ContentMatch>(schema->arena);
    m->valid_end = valid_end;
    m->schema = schema;
    states[state_len++] = ContentDfaState{bs_copy(bits), valid_end, m};
    return m;
  }

  ContentMatch* build(const ContentExprNode* root) {
    u64 counted = 0;
    if (!count_expr_positions(root, &counted)) return nullptr;
    total_pos = (u32)counted;
    words = total_pos ? (total_pos + 63) / 64 : 1;
    if (total_pos) {
      pos_type = arena_array<const NodeType*>(tmp, total_pos);
      pos_key = arena_array<u32>(tmp, total_pos);
      pos_follow = (u64*)arena_alloc_zero(tmp, sizeof(u64) * words * total_pos, alignof(u64));
    }
    ContentPosTriple rt = build_triple(root, 0);
    ContentMatch* start = get_or_create_state(rt.first, rt.nullable);

    u32* active = total_pos ? arena_array<u32>(tmp, total_pos) : nullptr;
    const NodeType** edge_types = total_pos ? arena_array<const NodeType*>(tmp, total_pos) : nullptr;
    u64* next_bits = bs_zero();

    for (u32 si = 0; si < state_len; si++) {
      const u64* cur_bits = states[si].bits;
      ContentMatch* cur_match = states[si].match;
      u32 active_n = 0;
      for (u32 w = 0; w < words; w++) {
        u64 b = cur_bits[w];
        while (b) {
          u32 bit = (u32)__builtin_ctzll(b);
          b &= b - 1;
          active[active_n++] = (w << 6) | bit;
        }
      }
      // Order positions by entry key descending, then position index ascending.
      for (u32 i = 1; i < active_n; i++) {
        u32 p = active[i];
        u32 kp = pos_key[p];
        u32 j = i;
        while (j > 0) {
          u32 q = active[j - 1];
          u32 kq = pos_key[q];
          if (kq > kp || (kq == kp && q < p)) break;
          active[j] = q;
          j--;
        }
        active[j] = p;
      }
      u32 edge_n = 0;
      for (u32 i = 0; i < active_n; i++) {
        const NodeType* t = pos_type[active[i]];
        bool dup = false;
        for (u32 j = 0; j < edge_n; j++) {
          if (edge_types[j] == t) {
            dup = true;
            break;
          }
        }
        if (!dup) edge_types[edge_n++] = t;
      }
      ContentEdge* edges = edge_n ? arena_array<ContentEdge>(schema->arena, edge_n) : nullptr;
      bool abs = true;
      for (u32 ei = 0; ei < edge_n; ei++) {
        const NodeType* t = edge_types[ei];
        memset(next_bits, 0, sizeof(u64) * words);
        bool next_end = false;
        for (u32 i = 0; i < active_n; i++) {
          u32 p = active[i];
          if (pos_type[p] != t) continue;
          bs_or(next_bits, follow_of(p));
          if (bs_test(rt.last, p)) next_end = true;
        }
        ContentMatch* target = get_or_create_state(next_bits, next_end);
        edges[ei] = ContentEdge{t, target};
        if (target != cur_match) abs = false;
      }
      cur_match->edges = Slice<const ContentEdge>(edges, edge_n);
      cur_match->absorbing = abs;
    }
    return start;
  }
};

void detect_repeat(ContentMatch* start) {
  if (start->absorbing) {
    if (start->valid_end && start->edges.len) start->repeat_state = start;
    return;
  }
  if (start->valid_end || !start->edges.len) return;
  const ContentMatch* r = start->edges[0].next;
  if (!r->absorbing || !r->valid_end || r->edges.len != start->edges.len) return;
  for (const ContentEdge& e : start->edges)
    if (e.next != r || !r->match_type(e.type)) return;
  start->repeat_state = r;
  start->repeat_min = 1;
}

}  // namespace

static const ContentMatch* compile_content_expr(Schema* schema, Str expr, const ContentMatch* empty, String* err) {
  ArenaScope scope(scratch());
  ContentExprParser parser{schema, scratch(), expr, 0, err};
  parser.skip_ws();
  if (parser.pos >= expr.len()) return empty;
  ContentExprNode* root = parser.parse_choice();
  if (parser.failed) return nullptr;
  parser.skip_ws();
  if (parser.pos < expr.len()) {
    parser.fail("text after the end of the expression");
    return nullptr;
  }

  ContentDfaBuilder builder{schema, scratch()};
  ContentMatch* start = builder.build(root);
  if (!start) {
    parser.fail("content expression exceeds maximum position count");
    return nullptr;
  }

  for (u32 i = 0; i < builder.state_len; i++) {
    ContentMatch* st = builder.states[i].match;
    if (st->valid_end) continue;
    bool has_creatable = false;
    for (const ContentEdge& e : st->edges) {
      if (!e.type->is_text && !(e.type->attrs.len > 0 && !e.type->default_attrs)) {
        has_creatable = true;
        break;
      }
    }
    if (!has_creatable) {
      if (err) {
        err->appendf("content expression \"%.*s\": a mandatory node can only be text or a type with required attributes",
                     (int)expr.len(), expr.ptr);
      }
      return nullptr;
    }
  }

  u32 n_types = schema->nodes.len ? schema->nodes.len : 1;
  for (u32 i = 0; i < builder.state_len; i++) {
    ContentMatch* st = builder.states[i].match;
    const ContentMatch** by =
        (const ContentMatch**)arena_alloc_zero(schema->arena, sizeof(const ContentMatch*) * n_types, alignof(const ContentMatch*));
    for (const ContentEdge& e : st->edges) by[e.type->index] = e.next;
    st->by_type = by;
    st->wrap_cache =
        (const TypeList**)arena_alloc_zero(schema->arena, sizeof(const TypeList*) * n_types, alignof(const TypeList*));
  }

  detect_repeat(start);
  return start;
}

// ------------------------------------------------------------------------------------------
// ContentMatch

const ContentMatch* ContentMatch::match_type(const NodeType* type) const {
  if (!type || type->schema != schema) return nullptr;
  return by_type[type->index];
}

const ContentMatch* ContentMatch::match_fragment(const Fragment& frag, i32 start, i32 end) const {
  if (end < 0) end = frag.child_count();
  const ContentMatch* cur = this;
  for (i32 i = start; i < end && cur; i++) cur = cur->match_type(frag.child(i)->type);
  return cur;
}

const ContentMatch* ContentMatch::match_trusted(const Fragment& frag, i32 start, i32 end) const {
  if (end < 0) end = frag.child_count();
  const ContentMatch* cur = this;
  for (i32 i = start; i < end; i++) {
    if (cur->absorbing) return cur;
    cur = cur->match_type(frag.child(i)->type);
    if (!cur) return nullptr;
  }
  return cur;
}

const ContentMatch* ContentMatch::match_tail(const Fragment& content, i32 index, const ContentMatch* truth) const {
  const ContentMatch* cur = this;
  for (i32 i = index, n = content.child_count(); i < n; i++) {
    if (cur == truth) return truth->match_trusted(content, i);
    if (cur->absorbing && truth->absorbing && truth->accepts_subset_of(cur)) return cur;
    const NodeType* type = content.child(i)->type;
    const ContentMatch* next = cur->match_type(type);
    if (!next) return nullptr;
    cur = next;
    if (!truth->absorbing) {
      const ContentMatch* t = truth->match_type(type);
      if (t) truth = t;
    }
  }
  return cur;
}

bool ContentMatch::accepts_subset_of(const ContentMatch* other) const {
  for (const ContentEdge& e : edges)
    if (!other->match_type(e.type)) return false;
  return true;
}

bool ContentMatch::inline_content() const { return edges.len != 0 && edges[0].type->is_inline(); }

const NodeType* ContentMatch::default_type() const {
  for (const ContentEdge& e : edges)
    if (!(e.type->is_text || e.type->has_required_attrs())) return e.type;
  return nullptr;
}

bool ContentMatch::compatible(const ContentMatch* other) const {
  for (const ContentEdge& a : edges)
    for (const ContentEdge& b : other->edges)
      if (a.type == b.type) return true;
  return false;
}

namespace {

struct FillBeforeState {
  const Fragment* after = nullptr;
  bool to_end = false;
  i32 start_index = 0;
  const ContentMatch* truth = nullptr;
  Fragment* out = nullptr;

  const ContentMatch** visited = nullptr;
  u32 visited_len = 0;
  u32 visited_cap = 0;
  bool visited_heap = false;

  const NodeType** path = nullptr;
  u32 path_len = 0;
  u32 path_cap = 0;
  bool path_heap = false;

  void push_visited(const ContentMatch* m) {
    if (visited_len == visited_cap) {
      u32 ncap = visited_cap * 2;
      const ContentMatch** nv = (const ContentMatch**)heap_alloc(sizeof(const ContentMatch*) * ncap);
      memcpy(nv, visited, sizeof(const ContentMatch*) * visited_len);
      if (visited_heap) heap_free(visited);
      visited = nv;
      visited_cap = ncap;
      visited_heap = true;
    }
    visited[visited_len++] = m;
  }

  void push_path(const NodeType* t) {
    if (path_len == path_cap) {
      u32 ncap = path_cap * 2;
      const NodeType** np = (const NodeType**)heap_alloc(sizeof(const NodeType*) * ncap);
      memcpy(np, path, sizeof(const NodeType*) * path_len);
      if (path_heap) heap_free(path);
      path = np;
      path_cap = ncap;
      path_heap = true;
    }
    path[path_len++] = t;
  }
};

bool fill_before_search(const ContentMatch* state, FillBeforeState& ctx) {
  const ContentMatch* matched = ctx.truth ? state->match_tail(*ctx.after, ctx.start_index, ctx.truth)
                                          : state->match_fragment(*ctx.after, ctx.start_index);
  if (matched && (!ctx.to_end || matched->valid_end)) {
    if (ctx.path_len == 0) {
      if (ctx.out) *ctx.out = Fragment();
      return true;
    }
    NodeRef refs_stack[32];
    const Node* ptrs_stack[32];
    Array<NodeRef> refs_heap;
    Array<const Node*> ptrs_heap;
    NodeRef* refs = refs_stack;
    const Node** ptrs = ptrs_stack;
    if (ctx.path_len > 32) {
      refs_heap.reserve(ctx.path_len);
      ptrs_heap.reserve(ctx.path_len);
      for (u32 i = 0; i < ctx.path_len; i++) {
        refs_heap.push(NodeRef());
        ptrs_heap.push(nullptr);
      }
      refs = refs_heap.data;
      ptrs = ptrs_heap.data;
    }
    for (u32 i = 0; i < ctx.path_len; i++) {
      refs[i] = ctx.path[i]->create_and_fill();
      if (!refs[i]) return false;
      ptrs[i] = refs[i].get();
    }
    if (ctx.out) *ctx.out = Fragment::from_array(Slice<const Node* const>(ptrs, ctx.path_len));
    return true;
  }
  for (const ContentEdge& e : state->edges) {
    if (e.type->is_text || e.type->has_required_attrs()) continue;
    bool seen = false;
    for (u32 i = 0; i < ctx.visited_len; i++) {
      if (ctx.visited[i] == e.next) {
        seen = true;
        break;
      }
    }
    if (seen) continue;
    ctx.push_visited(e.next);
    ctx.push_path(e.type);
    if (fill_before_search(e.next, ctx)) return true;
    ctx.path_len--;
  }
  return false;
}

}  // namespace

bool ContentMatch::fill_before(const Fragment& after, bool to_end, i32 start_index, const ContentMatch* truth, Fragment* out) const {
  const ContentMatch* visited_inline[32];
  const NodeType* path_inline[32];
  FillBeforeState ctx;
  ctx.after = &after;
  ctx.to_end = to_end;
  ctx.start_index = start_index;
  ctx.truth = truth;
  ctx.out = out;
  ctx.visited = visited_inline;
  ctx.visited_len = 1;
  ctx.visited_cap = 32;
  visited_inline[0] = this;
  ctx.path = path_inline;
  ctx.path_len = 0;
  ctx.path_cap = 32;
  bool ok = fill_before_search(this, ctx);
  if (ctx.visited_heap) heap_free(ctx.visited);
  if (ctx.path_heap) heap_free(ctx.path);
  return ok;
}

static const TypeList kNoWrapping{nullptr, -1};

namespace {

struct WrapQueueEntry {
  const ContentMatch* state;
  const NodeType* wrapper;
  i32 parent;
};

}  // namespace

bool ContentMatch::find_wrapping(const NodeType* target, TypeList* out) const {
  if (!target || target->schema != schema) return false;
  const TypeList* cached = wrap_cache[target->index];
  if (cached) {
    if (cached == &kNoWrapping) return false;
    if (out) *out = *cached;
    return true;
  }

  ArenaScope scope(scratch());
  u32 n_types = schema->nodes.len;
  u8* seen = (u8*)arena_alloc_zero(scratch(), n_types ? n_types : 1);
  WrapQueueEntry* queue = arena_array<WrapQueueEntry>(scratch(), n_types + 1);
  u32 head = 0;
  u32 tail = 0;
  queue[tail++] = WrapQueueEntry{this, nullptr, -1};

  while (head < tail) {
    i32 cur_idx = (i32)head;
    WrapQueueEntry cur = queue[head++];
    if (cur.state->match_type(target)) {
      i32 count = 0;
      for (i32 p = cur_idx; p > 0; p = queue[p].parent) count++;
      Arena& sa = ((Schema*)schema)->arena;
      TypeList* list = arena_new<TypeList>(sa);
      if (count > 0) {
        const NodeType** types = arena_array<const NodeType*>(sa, (u32)count);
        i32 slot = count - 1;
        for (i32 p = cur_idx; p > 0; p = queue[p].parent) types[slot--] = queue[p].wrapper;
        list->types = types;
        list->count = count;
      } else {
        list->types = nullptr;
        list->count = 0;
      }
      wrap_cache[target->index] = list;
      if (out) *out = *list;
      return true;
    }
    for (const ContentEdge& e : cur.state->edges) {
      if (e.type->is_leaf || e.type->has_required_attrs() || seen[e.type->index]) continue;
      if (cur.wrapper != nullptr && !e.next->valid_end) continue;
      seen[e.type->index] = 1;
      queue[tail++] = WrapQueueEntry{e.type->content_match, e.type, cur_idx};
    }
  }

  wrap_cache[target->index] = &kNoWrapping;
  return false;
}

// ------------------------------------------------------------------------------------------
// NodeType and MarkType

namespace {

i32 attr_index_impl(Slice<const AttrDef> defs, Str name) {
  for (u32 i = 0; i < defs.len; i++)
    if (defs[i].name == name) return (i32)i;
  return -1;
}

bool attr_value_ok(const Value& v, u8 mask) {
  return mask == 0 || (mask & (1u << (u32)v.kind)) != 0;
}

AttrsRef build_attr_values(Slice<const AttrDef> defs, const Attrs* default_attrs, Slice<const AttrInit> init, const char** err) {
  if (err) *err = nullptr;
  if (init.len == 0 && default_attrs) return AttrsRef(default_attrs);
  for (const AttrInit& item : init) {
    if (attr_index_impl(defs, item.name) < 0) {
      if (err) *err = "unsupported attribute";
      return AttrsRef();
    }
  }
  if (defs.len == 0) return AttrsRef();

  const Value* chosen_stack[32];
  ArenaScope scope(scratch());
  const Value** chosen = defs.len <= 32 ? chosen_stack : arena_array<const Value*>(scratch(), defs.len);
  for (u32 i = 0; i < defs.len; i++) {
    const AttrDef& d = defs[i];
    const Value* supplied = nullptr;
    for (u32 j = init.len; j > 0; j--) {
      if (init[j - 1].name == d.name) {
        supplied = &init[j - 1].value;
        break;
      }
    }
    if (supplied) {
      if (!attr_value_ok(*supplied, d.validate)) {
        if (err) *err = "invalid attribute value type";
        return AttrsRef();
      }
      chosen[i] = supplied;
    } else if (d.has_default) {
      chosen[i] = &d.default_value;
    } else {
      if (err) *err = "a required attribute has no value";
      return AttrsRef();
    }
  }

  Attrs* a = attrs_alloc((u32)defs.len);
  Value* vals = attrs_values(a);
  for (u32 i = 0; i < defs.len; i++) vals[i] = *chosen[i];
  return AttrsRef::adopt(a);
}

}  // namespace

bool NodeType::is_in_group(Str group) const {
  for (Str g : groups)
    if (g == group) return true;
  return false;
}

bool NodeType::has_required_attrs() const {
  for (const AttrDef& d : attrs)
    if (!d.has_default) return true;
  return false;
}

i32 NodeType::attr_index(Str n) const { return attr_index_impl(attrs, n); }

i32 MarkType::attr_index(Str n) const { return attr_index_impl(attrs, n); }

bool NodeType::compatible_content(const NodeType* other) const {
  return this == other || content_match->compatible(other->content_match);
}

bool NodeType::same_content_rules(const NodeType* other) const {
  if (this == other) return true;
  if (content_match != other->content_match) return false;
  if (all_marks != other->all_marks) return false;
  if (!all_marks) {
    for (u32 r = 0; r < schema->marks.len; r++)
      if (mark_allowed[r] != other->mark_allowed[r]) return false;
  }
  return true;
}

bool NodeType::allows_mark_type(const MarkType* type) const {
  return all_marks || mark_allowed[type->rank] != 0;
}

bool NodeType::allows_marks(const MarkSet* marks) const {
  if (all_marks || !marks) return true;
  const Mark* const* items = marks->items();
  for (u32 i = 0; i < marks->count; i++)
    if (!mark_allowed[items[i]->type->rank]) return false;
  return true;
}

bool NodeType::allows_marks_of(const NodeType* other) const {
  if (this == other || all_marks) return true;
  if (other->all_marks) return false;
  for (u32 r = 0; r < schema->marks.len; r++)
    if (other->mark_allowed[r] && !mark_allowed[r]) return false;
  return true;
}

MarkSetRef NodeType::allowed_marks(const MarkSet* marks) const {
  if (allows_marks(marks)) return MarkSetRef(marks);
  u32 n = marks->count;
  const Mark* const* items = marks->items();
  const Mark* stack_buf[64];
  ArenaScope scope(scratch());
  const Mark** kept = n <= 64 ? stack_buf : arena_array<const Mark*>(scratch(), n);
  u32 kept_n = 0;
  for (u32 i = 0; i < n; i++)
    if (mark_allowed[items[i]->type->rank]) kept[kept_n++] = items[i];
  return mark_set_from(Slice<const Mark* const>(kept, kept_n));
}

bool NodeType::valid_content(const Fragment& content) const {
  const ContentMatch* m = content_match->match_fragment(content);
  if (!m || !m->valid_end) return false;
  if (!all_marks) {
    for (i32 i = 0, n = content.child_count(); i < n; i++)
      if (!allows_marks(content.child(i)->marks)) return false;
  }
  return true;
}

AttrsRef NodeType::compute_attrs(Slice<const AttrInit> init, const char** err) const {
  return build_attr_values(attrs, default_attrs, init, err);
}

AttrsRef MarkType::compute_attrs(Slice<const AttrInit> init, const char** err) const {
  return build_attr_values(attrs, default_attrs, init, err);
}

bool NodeType::check_attrs(const Attrs* a, const char** err) const {
  u32 n = a ? a->count : 0;
  if (n != attrs.len) {
    if (err) *err = "attribute count does not match the type";
    return false;
  }
  for (u32 i = 0; i < n; i++) {
    if (!attr_value_ok(a->values()[i], attrs[i].validate)) {
      if (err) *err = "invalid attribute value type";
      return false;
    }
  }
  return true;
}

AttrsRef NodeType::with_attr(const Attrs* base, Str name, const Value& value, const char** err) const {
  if (err) *err = nullptr;
  i32 index = attr_index(name);
  if (index < 0) {
    if (err) *err = "unsupported attribute";
    return AttrsRef();
  }
  if (!attr_value_ok(value, attrs[(u32)index].validate)) {
    if (err) *err = "invalid attribute value type";
    return AttrsRef();
  }
  if (!base) base = default_attrs;
  if (!base) {
    AttrInit single{name, value};
    return compute_attrs(Slice<const AttrInit>(&single, 1), err);
  }
  Attrs* out = attrs_alloc((u32)attrs.len);
  Value* vals = attrs_values(out);
  const Value* src = base->values();
  for (u32 i = 0; i < attrs.len; i++) vals[i] = ((i32)i == index) ? value : src[i];
  return AttrsRef::adopt(out);
}

// ------------------------------------------------------------------------------------------
// Schema construction

void retain(const Schema* s) { s->rc++; }

void* Schema::cached(const void* key) const {
  for (const CacheSlot& c : cache)
    if (c.key == key) return c.data;
  return nullptr;
}

void Schema::set_cached(const void* key, void* data, void (*free_fn)(void* data)) const {
  CacheSlot* slot = nullptr;
  for (CacheSlot& c : cache) {
    if (c.key == key) {
      slot = &c;
      break;
    }
    if (!slot && !c.key) slot = &c;
  }
  IW_CHECK(slot);
  if (slot->key && slot->free) slot->free(slot->data);
  *slot = CacheSlot{key, data, free_fn};
}

void Schema::clear_cached() const {
  for (CacheSlot& c : cache) {
    CacheSlot slot = c;
    c = CacheSlot{};
    if (slot.key && slot.free) slot.free(slot.data);
  }
}

static void schema_destroy(Schema* s) {
  s->clear_cached();
#if IW_DEBUG
  if (s->live_nodes != 0) IW_PANIC("schema destroyed with %lld live nodes", (long long)s->live_nodes);
#endif
  for (MarkType* t : s->marks) {
    if (t->instance) {
      const Mark* m = t->instance;
      t->instance = nullptr;
      release(m);
    }
  }
  for (NodeType* t : s->nodes)
    if (t->default_attrs) release(t->default_attrs);
  for (MarkType* t : s->marks)
    if (t->default_attrs) release(t->default_attrs);
  for (NodeType* t : s->nodes) {
    for (const AttrDef& d : t->attrs) d.default_value.~Value();
  }
  for (MarkType* t : s->marks) {
    for (const AttrDef& d : t->attrs) d.default_value.~Value();
  }
  IW_ASSERT(s->mark_table.len == 0 && s->set_table.len == 0);
  intern_free(s->mark_table);
  intern_free(s->set_table);
  Arena a = s->arena;
  s->~Schema();
  heap_free(s);
  arena_destroy(a);
}

void release(const Schema* s) {
  if (--s->rc == 0) schema_destroy((Schema*)s);
}

const NodeType* Schema::node_type(Str name) const {
  for (const NodeType* t : nodes)
    if (t->name == name) return t;
  return nullptr;
}

const MarkType* Schema::mark_type(Str name) const {
  for (const MarkType* t : marks)
    if (t->name == name) return t;
  return nullptr;
}

static Str arena_str(Arena& a, Str s) {
  if (!s.len()) return Str("");
  char* p = arena_array<char>(a, s.len());
  memcpy(p, s.ptr, s.len());
  return Str(p, s.len());
}

static Slice<const Str> split_words(Arena& a, Str s) {
  Array<Str> words;
  for (usize i = 0; i < s.len();) {
    while (i < s.len() && s[i] == ' ') i++;
    usize j = i;
    while (j < s.len() && s[j] != ' ') j++;
    if (j > i) words.push(arena_str(a, sub(s, i, j - i)));
    i = j;
  }
  Str* out = arena_array<Str>(a, words.len ? words.len : 1);
  for (u32 i = 0; i < words.len; i++) out[i] = words[i];
  return Slice<const Str>(out, words.len);
}

// Parse rules with their strings in the schema arena (specs may be built at runtime).
static Slice<const ParseRule> copy_parse_rules(Arena& a, Slice<const ParseRule> rules) {
  if (!rules.len) return {};
  ParseRule* out = arena_array<ParseRule>(a, rules.len);
  for (u32 i = 0; i < rules.len; i++) {
    out[i] = rules[i];
    out[i].tag = arena_str(a, rules[i].tag);
    out[i].style = arena_str(a, rules[i].style);
    out[i].content_element = arena_str(a, rules[i].content_element);
  }
  return Slice<const ParseRule>(out, rules.len);
}

static bool parse_validate(Str spec, u8* out) {
  u8 mask = 0;
  for (usize i = 0; i < spec.len();) {
    usize j = i;
    while (j < spec.len() && spec[j] != '|') j++;
    Str t = sub(spec, i, j - i);
    if (t == Str("null")) mask |= 1u << (u32)ValueKind::Null;
    else if (t == Str("boolean")) mask |= 1u << (u32)ValueKind::Bool;
    else if (t == Str("number")) mask |= 1u << (u32)ValueKind::Number;
    else if (t == Str("string")) mask |= 1u << (u32)ValueKind::String;
    else if (t == Str("object")) mask |= (1u << (u32)ValueKind::Array) | (1u << (u32)ValueKind::Object);
    else if (t == Str("undefined")) mask |= 0;
    else return false;
    i = j + 1;
  }
  *out = mask;
  return true;
}

static bool build_attrs(Arena& a, Slice<const AttrSpec> specs, Slice<const AttrDef>* out, const Attrs** defaults, String* err, Str owner) {
  // AttrDef holds a Value: placement-constructed here, destroyed with the schema.
  AttrDef* defs = (AttrDef*)arena_alloc(a, sizeof(AttrDef) * (specs.len ? specs.len : 1), alignof(AttrDef));
  bool all_default = true;
  for (u32 i = 0; i < specs.len; i++) {
    const AttrSpec& s = specs[i];
    AttrDef* d = IW_NEW(defs + i) AttrDef();
    d->name = arena_str(a, s.name);
    d->has_default = !s.required;
    if (d->has_default) d->default_value = s.default_value;
    if (s.validate.len() && !parse_validate(s.validate, &d->validate)) {
      if (err) err->appendf("Invalid validate type '%.*s' for attribute %.*s of %.*s", (int)s.validate.len(), s.validate.ptr,
                            (int)s.name.len(), s.name.ptr, (int)owner.len(), owner.ptr);
      return false;
    }
    all_default = all_default && d->has_default;
  }
  *out = Slice<const AttrDef>(defs, specs.len);
  *defaults = nullptr;
  if (specs.len && all_default) {
    Attrs* da = attrs_alloc((u32)specs.len);
    Value* v = attrs_values(da);
    for (u32 i = 0; i < specs.len; i++) v[i] = defs[i].default_value;
    *defaults = da;
  }
  return true;
}

static bool resolve_mark_list(const Schema* schema, Str list, u8* flags, String* err) {
  for (usize i = 0; i < list.len();) {
    while (i < list.len() && list[i] == ' ') i++;
    usize j = i;
    while (j < list.len() && list[j] != ' ') j++;
    if (j == i) break;
    Str word = sub(list, i, j - i);
    i = j;

    const MarkType* exact = schema->mark_type(word);
    if (exact) {
      flags[exact->rank] = 1;
      continue;
    }
    bool matched = false;
    if (word == Str("_")) {
      for (u32 r = 0; r < schema->marks.len; r++) {
        flags[r] = 1;
        matched = true;
      }
    } else {
      for (const MarkType* mt : schema->marks) {
        for (Str g : mt->groups) {
          if (g == word) {
            flags[mt->rank] = 1;
            matched = true;
            break;
          }
        }
      }
    }
    if (!matched) {
      if (err) err->appendf("mark name or group \"%.*s\" is not defined", (int)word.len(), word.ptr);
      return false;
    }
  }
  return true;
}

namespace {

bool init_schema_nodes(Schema* schema, const SchemaSpec& spec, NodeType** node_table, String* err) {
  Arena& arena = schema->arena;
  for (u32 idx = 0; idx < spec.nodes.len; idx++) {
    const NodeSpec& node_spec = spec.nodes[idx];
    if (schema->node_type(node_spec.name)) {
      if (err) err->appendf("Duplicate node type '%.*s'", (int)node_spec.name.len(), node_spec.name.ptr);
      return false;
    }
    NodeType* node_type = arena_new<NodeType>(arena);
    node_type->name = arena_str(arena, node_spec.name);
    node_type->index = (u16)idx;
    node_type->schema = schema;
    node_type->groups = split_words(arena, node_spec.group);
    if (!build_attrs(arena, node_spec.attrs, &node_type->attrs, &node_type->default_attrs, err, node_spec.name)) {
      return false;
    }
    node_type->is_text = (node_spec.name == Str("text"));
    node_type->is_block = !(node_spec.inline_ || node_type->is_text);
    node_type->to_text = node_spec.to_text;
    node_type->role = arena_str(arena, node_spec.role);
    node_type->user = node_spec.user;
    node_type->version = node_spec.version ? node_spec.version : 1;
    node_type->migrate = node_spec.migrate;
    node_type->to_dom = node_spec.to_dom;
    node_type->parse_dom = copy_parse_rules(arena, node_spec.parse_dom);
    node_table[idx] = node_type;
    schema->nodes.len = idx + 1;
  }
  return true;
}

bool init_schema_marks(Schema* schema, const SchemaSpec& spec, MarkType** mark_table, String* err) {
  Arena& arena = schema->arena;
  for (u32 rank = 0; rank < spec.marks.len; rank++) {
    const MarkSpec& mark_spec = spec.marks[rank];
    if (schema->mark_type(mark_spec.name)) {
      if (err) err->appendf("Duplicate mark type '%.*s'", (int)mark_spec.name.len(), mark_spec.name.ptr);
      return false;
    }
    if (schema->node_type(mark_spec.name)) {
      if (err) {
        err->appendf("the name \"%.*s\" is used by a node type and a mark type", (int)mark_spec.name.len(),
                     mark_spec.name.ptr);
      }
      return false;
    }
    MarkType* mark_type = arena_new<MarkType>(arena);
    mark_type->name = arena_str(arena, mark_spec.name);
    mark_type->rank = (i32)rank;
    mark_type->schema = schema;
    if (!build_attrs(arena, mark_spec.attrs, &mark_type->attrs, &mark_type->default_attrs, err, mark_spec.name)) {
      return false;
    }
    mark_type->inclusive = mark_spec.inclusive.or_(true);
    mark_type->spanning = mark_spec.spanning.or_(true);
    mark_type->code = mark_spec.code;
    mark_type->groups = split_words(arena, mark_spec.group);
    mark_type->user = mark_spec.user;
    mark_type->version = mark_spec.version ? mark_spec.version : 1;
    mark_type->migrate = mark_spec.migrate;
    mark_type->to_dom = mark_spec.to_dom;
    mark_type->parse_dom = copy_parse_rules(arena, mark_spec.parse_dom);
    mark_table[rank] = mark_type;
    schema->marks.len = rank + 1;
  }
  return true;
}

bool compile_schema_content(Schema* schema, const SchemaSpec& spec, NodeType** node_table, const ContentMatch* empty_match,
                            String* err) {
  for (u32 idx = 0; idx < spec.nodes.len; idx++) {
    Str expr = spec.nodes[idx].content;
    const ContentMatch* compiled = nullptr;
    for (u32 prev = 0; prev < idx; prev++) {
      if (spec.nodes[prev].content == expr) {
        compiled = node_table[prev]->content_match;
        break;
      }
    }
    if (!compiled) {
      compiled = compile_content_expr(schema, expr, empty_match, err);
      if (!compiled) return false;
    }
    node_table[idx]->content_match = compiled;
  }
  return true;
}

bool wire_schema_node_rules(Schema* schema, const SchemaSpec& spec, NodeType** node_table, const ContentMatch* empty_match,
                            const NodeType** out_linebreak, String* err) {
  Arena& arena = schema->arena;
  u32 mark_slots = spec.marks.len ? spec.marks.len : 1;
  const NodeType* linebreak_type = nullptr;
  for (u32 idx = 0; idx < spec.nodes.len; idx++) {
    const NodeSpec& node_spec = spec.nodes[idx];
    NodeType* node_type = node_table[idx];
    node_type->inline_content = node_type->content_match->inline_content();
    node_type->is_leaf = (node_type->content_match == empty_match);
    node_type->is_textblock = node_type->is_block && node_type->inline_content;
    node_type->code = node_spec.code;
    node_type->atomic = node_spec.atomic.or_(node_type->is_leaf);
    node_type->wrappable = node_spec.wrappable.or_(node_type->is_text || !node_type->atomic);
    node_type->splittable = node_spec.splittable.or_(!node_type->atomic && !node_type->code);
    node_type->isolating = node_spec.isolating.or_(false);
    node_type->selectable = node_spec.selectable.or_(!node_type->is_text);
    node_type->draggable = node_spec.draggable;
    node_type->deletable = node_spec.deletable.or_(true);
    node_type->editable = node_spec.editable.or_(true);
    node_type->defining_as_context = node_spec.defining_as_context.or_(node_spec.defining);
    node_type->defining_for_content = node_spec.defining_for_content.or_(node_spec.defining);
    node_type->pre_whitespace =
        (node_spec.whitespace == Whitespace::Unset ? node_type->code : node_spec.whitespace == Whitespace::Pre);
    node_type->allow_gap_cursor =
        node_spec.allow_gap_cursor.set() ? (i8)(node_spec.allow_gap_cursor.or_(false) ? 1 : 0) : (i8)-1;

    if (node_spec.linebreak_replacement) {
      if (linebreak_type) {
        if (err) {
          err->appendf("\"%.*s\" is a second linebreak replacement type", (int)node_spec.name.len(), node_spec.name.ptr);
        }
        return false;
      }
      if (!node_type->is_inline() || !node_type->is_leaf) {
        if (err) {
          err->appendf("linebreak replacement type \"%.*s\" is not an inline leaf", (int)node_spec.name.len(),
                       node_spec.name.ptr);
        }
        return false;
      }
      linebreak_type = node_type;
      node_type->linebreak_replacement = true;
    }

    Str mark_expr = node_spec.marks;
    bool allow_all = (mark_expr.ptr && mark_expr == Str("_")) || (!mark_expr.ptr && node_type->inline_content);
    if (allow_all) {
      node_type->all_marks = true;
      node_type->mark_allowed = nullptr;
    } else {
      u8* allowed = (u8*)arena_alloc_zero(arena, mark_slots);
      if (mark_expr.len() > 0 && !resolve_mark_list(schema, mark_expr, allowed, err)) return false;
      node_type->all_marks = false;
      node_type->mark_allowed = allowed;
    }
  }
  *out_linebreak = linebreak_type;
  return true;
}

bool wire_schema_mark_exclusions(Schema* schema, const SchemaSpec& spec, MarkType** mark_table, String* err) {
  Arena& arena = schema->arena;
  u32 mark_slots = spec.marks.len ? spec.marks.len : 1;
  for (u32 rank = 0; rank < spec.marks.len; rank++) {
    const MarkSpec& mark_spec = spec.marks[rank];
    u8* excluded = (u8*)arena_alloc_zero(arena, mark_slots);
    if (!mark_spec.excludes.ptr) {
      excluded[rank] = 1;
    } else if (mark_spec.excludes.len() > 0) {
      if (!resolve_mark_list(schema, mark_spec.excludes, excluded, err)) return false;
    }
    mark_table[rank]->excluded = excluded;
  }
  return true;
}

}  // namespace

SchemaRef schema_create(const SchemaSpec& spec, String* err) {
  Schema* schema = IW_NEW(heap_alloc(sizeof(Schema))) Schema();
  SchemaRef owned = SchemaRef::adopt(schema);
  Arena& arena = schema->arena;
  arena_init(arena);

  u32 node_slots = spec.nodes.len ? spec.nodes.len : 1;
  u32 mark_slots = spec.marks.len ? spec.marks.len : 1;
  NodeType** node_table = arena_array<NodeType*>(arena, node_slots);
  MarkType** mark_table = arena_array<MarkType*>(arena, mark_slots);
  schema->nodes = Slice<NodeType* const>(node_table, 0);
  schema->marks = Slice<MarkType* const>(mark_table, 0);

  if (!init_schema_nodes(schema, spec, node_table, err)) return SchemaRef();
  if (!init_schema_marks(schema, spec, mark_table, err)) return SchemaRef();

  Str top_name = spec.top_node.len() ? spec.top_node : Str("doc");
  const NodeType* top_type = schema->node_type(top_name);
  if (!top_type) {
    if (err) err->appendf("the top node type \"%.*s\" is not defined", (int)top_name.len(), top_name.ptr);
    return SchemaRef();
  }
  const NodeType* text_type = schema->node_type(Str("text"));
  if (!text_type) {
    if (err) err->append("the schema has no \"text\" node type");
    return SchemaRef();
  }
  if (text_type->attrs.len != 0) {
    if (err) err->append("the \"text\" node type cannot have attributes");
    return SchemaRef();
  }

  ContentMatch* empty_match = arena_new<ContentMatch>(arena);
  empty_match->valid_end = true;
  empty_match->absorbing = true;
  empty_match->schema = schema;
  empty_match->by_type =
      (const ContentMatch**)arena_alloc_zero(arena, sizeof(const ContentMatch*) * node_slots, alignof(const ContentMatch*));
  empty_match->wrap_cache =
      (const TypeList**)arena_alloc_zero(arena, sizeof(const TypeList*) * node_slots, alignof(const TypeList*));

  if (!compile_schema_content(schema, spec, node_table, empty_match, err)) return SchemaRef();
  const NodeType* linebreak_type = nullptr;
  if (!wire_schema_node_rules(schema, spec, node_table, empty_match, &linebreak_type, err)) return SchemaRef();
  if (!wire_schema_mark_exclusions(schema, spec, mark_table, err)) return SchemaRef();

  schema->top_node_type = top_type;
  schema->text_type = text_type;
  schema->linebreak_replacement = linebreak_type;
  for (MarkType* mark_type : schema->marks) {
    if (mark_type->attrs.len == 0 || mark_type->default_attrs != nullptr) {
      mark_type->instance = mark_intern(mark_type, mark_type->default_attrs).leak();
    }
  }
  return owned;
}

}  // namespace iw::model
