// Model runtime: allocator, values, attrs, interned marks and mark sets.
#include "model/model.h"

namespace iw::model {

bool g_perf_on = false;
u64 g_perf_counts[64];

// ------------------------------------------------------------------------------------------
// Allocator: per-thread size classes of 16 bytes up to 512, bump-allocated from 64 KB slabs,
// recycled through free lists. Freed memory stays with the thread that frees it (objects may move
// between threads with their documents). Under ASan every object is a separate heap block, so
// use-after-free is caught at the faulting access.

namespace {

constexpr usize kGranule = 16;
constexpr usize kMaxSmall = 512;
constexpr usize kClasses = kMaxSmall / kGranule + 1;
constexpr usize kSlabSize = 64 * 1024;

struct FreeBlock {
  FreeBlock* next;
};

struct ThreadHeap {
  FreeBlock* free[kClasses];
  u8* bump;
  u8* bump_end;
  i64 live_bytes;
  i64 live_objects;
  i64 reserved;
  u64 allocs;
};

thread_local ThreadHeap t_heap;

}  // namespace

void* mem_alloc(usize size) {
  ThreadHeap& h = t_heap;
  h.live_bytes += (i64)size;
  h.live_objects++;
  h.allocs++;
#if IW_ASAN
  return heap_alloc(size);
#else
  if (size > kMaxSmall) return heap_alloc(size);
  usize cls = (size + kGranule - 1) / kGranule;
  if (cls == 0) cls = 1;
  FreeBlock* f = h.free[cls];
  if (f) {
    h.free[cls] = f->next;
    return f;
  }
  usize bytes = cls * kGranule;
  if ((usize)(h.bump_end - h.bump) < bytes) {
    h.bump = (u8*)heap_alloc(kSlabSize);
    h.bump_end = h.bump + kSlabSize;
    h.reserved += (i64)kSlabSize;
  }
  void* p = h.bump;
  h.bump += bytes;
  return p;
#endif
}

void mem_free(void* p, usize size) {
  if (!p) return;
  ThreadHeap& h = t_heap;
  h.live_bytes -= (i64)size;
  h.live_objects--;
#if IW_ASAN
  heap_free(p);
#else
  if (size > kMaxSmall) {
    heap_free(p);
    return;
  }
  usize cls = (size + kGranule - 1) / kGranule;
  if (cls == 0) cls = 1;
  FreeBlock* f = (FreeBlock*)p;
  f->next = h.free[cls];
  h.free[cls] = f;
#endif
}

MemStats mem_stats() {
  const ThreadHeap& h = t_heap;
  return {h.live_bytes, h.live_objects, h.reserved, h.allocs};
}

// ------------------------------------------------------------------------------------------
// Values

struct ValueHeap {
  mutable u32 rc;
  u32 len;
  const char* chars() const { return (const char*)(this + 1); }
  const Value* items() const { return (const Value*)(this + 1); }
  const ValueMember* members() const { return (const ValueMember*)(this + 1); }
};

const Value kNullValue;

static usize heap_bytes(ValueKind k, u32 len) {
  switch (k) {
    case ValueKind::String: return sizeof(ValueHeap) + len;
    case ValueKind::Array: return sizeof(ValueHeap) + (usize)len * sizeof(Value);
    default: return sizeof(ValueHeap) + (usize)len * sizeof(ValueMember);
  }
}

static bool heap_kind(ValueKind k) { return k == ValueKind::String || k == ValueKind::Array || k == ValueKind::Object; }

static void value_release(ValueKind k, const ValueHeap* h) {
  if (--h->rc) return;
  if (k == ValueKind::Array) {
    for (u32 i = 0; i < h->len; i++) h->items()[i].~Value();
  } else if (k == ValueKind::Object) {
    for (u32 i = 0; i < h->len; i++) h->members()[i].~ValueMember();
  }
  mem_free((void*)h, heap_bytes(k, h->len));
}

Value::Value(const Value& o) : kind(o.kind), b(o.b), num(o.num) {
  if (heap_kind(kind)) heap->rc++;
}

Value& Value::operator=(const Value& o) {
  if (heap_kind(o.kind)) o.heap->rc++;
  if (heap_kind(kind)) value_release(kind, heap);
  kind = o.kind;
  b = o.b;
  num = o.num;
  return *this;
}

Value& Value::operator=(Value&& o) {
  if (this != &o) {
    if (heap_kind(kind)) value_release(kind, heap);
    kind = o.kind;
    b = o.b;
    num = o.num;
    o.kind = ValueKind::Null;
  }
  return *this;
}

Value::~Value() {
  if (heap_kind(kind)) value_release(kind, heap);
}

Value Value::string(Str s) {
  ValueHeap* h = (ValueHeap*)mem_alloc(heap_bytes(ValueKind::String, (u32)s.len()));
  h->rc = 1;
  h->len = (u32)s.len();
  if (s.len()) memcpy((char*)(h + 1), s.ptr, s.len());
  Value v;
  v.kind = ValueKind::String;
  v.heap = h;
  return v;
}

Value Value::array(Slice<const Value> items) {
  ValueHeap* h = (ValueHeap*)mem_alloc(heap_bytes(ValueKind::Array, (u32)items.len));
  h->rc = 1;
  h->len = (u32)items.len;
  Value* out = (Value*)(h + 1);
  for (usize i = 0; i < items.len; i++) IW_NEW(out + i) Value(items[i]);
  Value v;
  v.kind = ValueKind::Array;
  v.heap = h;
  return v;
}

Value Value::object(Slice<const ValueMember> members) {
  ValueHeap* h = (ValueHeap*)mem_alloc(heap_bytes(ValueKind::Object, (u32)members.len));
  h->rc = 1;
  h->len = (u32)members.len;
  ValueMember* out = (ValueMember*)(h + 1);
  for (usize i = 0; i < members.len; i++) IW_NEW(out + i) ValueMember(members[i]);
  Value v;
  v.kind = ValueKind::Object;
  v.heap = h;
  return v;
}

bool Value::truthy() const {
  switch (kind) {
    case ValueKind::Null: return false;
    case ValueKind::Bool: return b;
    case ValueKind::Number: return num != 0 && num == num;
    case ValueKind::String: return heap->len != 0;
    default: return true;
  }
}

Str Value::str() const { return kind == ValueKind::String ? Str(heap->chars(), heap->len) : Str(); }

Slice<const Value> Value::items() const {
  return kind == ValueKind::Array ? Slice<const Value>(heap->items(), heap->len) : Slice<const Value>();
}

Slice<const ValueMember> Value::members() const {
  return kind == ValueKind::Object ? Slice<const ValueMember>(heap->members(), heap->len) : Slice<const ValueMember>();
}

const Value& Value::get(Str key) const {
  for (const ValueMember& m : members())
    if (m.key.str() == key) return m.value;
  return kNullValue;
}

void value_members_unique(Array<ValueMember>& members) {
  u32 n = members.len, kept = 0;
  if (n < 2) return;
  HashMap<Str, u8> seen;
  if (n > 16) seen.reserve(n);
  for (u32 i = 0; i < n; i++) {
    Str key = members[i].key.str();
    bool repeat = false;
    if (n > 16) {
      bool added = false;
      seen.get_or_add(key, &added);
      repeat = !added;
    } else {
      for (u32 j = 0; j < kept && !repeat; j++) repeat = members[j].key.str() == key;
    }
    if (repeat) continue;
    if (kept != i) members[kept] = move(members[i]);
    kept++;
  }
  members.resize(kept);
}

bool operator==(const Value& a, const Value& x) {
  if (a.kind != x.kind) return false;
  switch (a.kind) {
    case ValueKind::Null: return true;
    case ValueKind::Bool: return a.b == x.b;
    case ValueKind::Number: return a.num == x.num;
    case ValueKind::String: return a.heap == x.heap || a.str() == x.str();
    case ValueKind::Array: {
      if (a.heap == x.heap) return true;
      Slice<const Value> p = a.items(), q = x.items();
      if (p.len != q.len) return false;
      for (usize i = 0; i < p.len; i++)
        if (!(p[i] == q[i])) return false;
      return true;
    }
    case ValueKind::Object: {
      if (a.heap == x.heap) return true;
      Slice<const ValueMember> p = a.members(), q = x.members();
      if (p.len != q.len) return false;
      // Keys are unique; objects with the same keys usually list them in the same order.
      for (usize i = 0; i < p.len; i++) {
        const ValueMember& m = p[i];
        const ValueMember* found = q[i].key.str() == m.key.str() ? &q[i] : nullptr;
        for (usize j = 0; !found && j < q.len; j++)
          if (q[j].key.str() == m.key.str()) found = &q[j];
        if (!found || !(found->value == m.value)) return false;
      }
      return true;
    }
  }
  return false;
}

u64 hash_value(const Value& v) {
  switch (v.kind) {
    case ValueKind::Null: return 0x9e37;
    case ValueKind::Bool: return v.b ? 0x51 : 0x50;
    case ValueKind::Number: {
      f64 n = v.num == 0 ? 0.0 : v.num;  // -0 == 0
      u64 bits;
      memcpy(&bits, &n, 8);
      return hash_u64(bits);
    }
    case ValueKind::String: return hash_bytes(v.str().ptr, v.str().len(), 7);
    case ValueKind::Array: {
      u64 h = 0xa11a;
      for (const Value& x : v.items()) h = hash_combine(h, hash_value(x));
      return h;
    }
    case ValueKind::Object: {
      u64 h = 0x0b1ec7;
      for (const ValueMember& m : v.members()) h += hash_combine(hash_value(m.key), hash_value(m.value));  // any order
      return h;
    }
  }
  return 0;
}

void append_value(String& out, const Value& v) {
  switch (v.kind) {
    case ValueKind::Null: out.append("null"); break;
    case ValueKind::Bool: out.append(v.b ? Str("true") : Str("false")); break;
    case ValueKind::Number:
      if (v.num == (f64)(i64)v.num && fabs(v.num) < 9e15) out.appendf("%lld", (long long)v.num);
      else out.appendf("%.17g", v.num);
      break;
    case ValueKind::String: {
      out.append('"');
      for (char c : v.str()) {
        if (c == '"' || c == '\\') out.append('\\');
        if ((u8)c < 0x20) out.appendf("\\u%04x", (u32)(u8)c);
        else out.append(c);
      }
      out.append('"');
      break;
    }
    case ValueKind::Array: {
      out.append('[');
      bool first = true;
      for (const Value& x : v.items()) {
        if (!first) out.append(',');
        first = false;
        append_value(out, x);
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
        append_value(out, m.key);
        out.append(':');
        append_value(out, m.value);
      }
      out.append('}');
      break;
    }
  }
}

// ------------------------------------------------------------------------------------------
// Attrs

void retain(const Attrs* a) { a->rc++; }

void release(const Attrs* a) {
  if (--a->rc) return;
  for (u32 i = 0; i < a->count; i++) a->values()[i].~Value();
  mem_free((void*)a, sizeof(Attrs) + (usize)a->count * sizeof(Value));
}

// Fresh attrs with count values, all null.
Attrs* attrs_alloc(u32 count) {
  Attrs* a = (Attrs*)mem_alloc(sizeof(Attrs) + (usize)count * sizeof(Value));
  a->rc = 1;
  a->count = count;
  Value* v = (Value*)(a + 1);
  for (u32 i = 0; i < count; i++) IW_NEW(v + i) Value();
  return a;
}

Value* attrs_values(Attrs* a) { return (Value*)(a + 1); }

bool attrs_eq(const Attrs* a, const Attrs* b) {
  if (a == b) return true;
  u32 na = a ? a->count : 0, nb = b ? b->count : 0;
  if (na != nb) return false;
  for (u32 i = 0; i < na; i++)
    if (!(a->values()[i] == b->values()[i])) return false;
  return true;
}

static u64 attrs_hash(const Attrs* a) {
  u64 h = 0x5eed;
  if (a)
    for (u32 i = 0; i < a->count; i++) h = hash_combine(h, hash_value(a->values()[i]));
  return h;
}

// ------------------------------------------------------------------------------------------
// Intern tables: open addressing with linear probing and tombstones.

static void* const kTomb = (void*)1;

static void intern_grow(InternTable& t, u64 (*hash_of)(const void*)) {
  u32 cap = t.cap ? (t.len * 2 + 16 > t.cap ? t.cap * 2 : t.cap) : 64;
  void** slots = (void**)heap_alloc_zero(sizeof(void*) * cap);
  for (u32 i = 0; i < t.cap; i++) {
    void* p = t.slots[i];
    if (!p || p == kTomb) continue;
    u32 at = (u32)hash_of(p) & (cap - 1);
    while (slots[at]) at = (at + 1) & (cap - 1);
    slots[at] = p;
  }
  heap_free(t.slots);
  t.slots = slots;
  t.cap = cap;
  t.dead = 0;
}

// Calls eq(candidate) for objects with a matching hash; returns the first match or null.
template<typename Eq> static void* intern_find(const InternTable& t, u64 hash, Eq&& eq) {
  if (!t.cap) return nullptr;
  for (u32 at = (u32)hash & (t.cap - 1);; at = (at + 1) & (t.cap - 1)) {
    void* p = t.slots[at];
    if (!p) return nullptr;
    if (p != kTomb && eq(p)) return p;
  }
}

static void intern_insert(InternTable& t, void* obj, u64 hash, u64 (*hash_of)(const void*)) {
  if ((t.len + t.dead + 1) * 4 > t.cap * 3) intern_grow(t, hash_of);
  u32 at = (u32)hash & (t.cap - 1);
  while (t.slots[at] && t.slots[at] != kTomb) at = (at + 1) & (t.cap - 1);
  if (t.slots[at] == kTomb) t.dead--;
  t.slots[at] = obj;
  t.len++;
}

static void intern_remove(InternTable& t, const void* obj, u64 hash) {
  for (u32 at = (u32)hash & (t.cap - 1);; at = (at + 1) & (t.cap - 1)) {
    void* p = t.slots[at];
    IW_ASSERT(p);
    if (p == obj) {
      t.slots[at] = kTomb;
      t.len--;
      t.dead++;
      return;
    }
  }
}

void intern_free(InternTable& t) {
  heap_free(t.slots);
  t = InternTable{};
}

// ------------------------------------------------------------------------------------------
// Marks

static u64 mark_hash_of(const void* p) { return ((const Mark*)p)->hash; }

static u64 mark_hash(const MarkType* type, const Attrs* attrs) {
  return hash_combine(hash_u64((u64)(uintptr_t)type), attrs_hash(attrs));
}

void retain(const Mark* m) { m->rc++; }

void release(const Mark* m) {
  if (--m->rc) return;
  intern_remove(m->type->schema->mark_table, m, m->hash);
  if (m->attrs) release(m->attrs);
  mem_free((void*)m, sizeof(Mark));
}

// The interned mark for (type, attrs). attrs must be complete (or null for attr-less types).
MarkRef mark_intern(const MarkType* type, const Attrs* attrs) {
  if (attrs && attrs->count == 0) attrs = nullptr;
  u64 h = (u32)mark_hash(type, attrs);
  const Schema* schema = type->schema;
  void* found = intern_find(schema->mark_table, h, [&](void* p) {
    const Mark* m = (const Mark*)p;
    return m->hash == h && m->type == type && attrs_eq(m->attrs, attrs);
  });
  if (found) return MarkRef((const Mark*)found);
  Mark* m = (Mark*)mem_alloc(sizeof(Mark));
  m->rc = 1;
  m->hash = (u32)h;
  m->type = type;
  m->attrs = attrs;
  if (attrs) retain(attrs);
  intern_insert(schema->mark_table, m, h, mark_hash_of);
  return MarkRef::adopt(m);
}

const Value& Mark::attr(Str name) const {
  i32 i = type->attr_index(name);
  return i >= 0 && attrs ? attrs->values()[i] : kNullValue;
}

// ------------------------------------------------------------------------------------------
// Mark sets

static u64 set_hash(const Mark* const* marks, u32 n) {
  u64 h = 0x5e7;
  for (u32 i = 0; i < n; i++) h = hash_combine(h, (u64)(uintptr_t)marks[i]);
  return h;
}

static u64 set_hash_of(const void* p) { return ((const MarkSet*)p)->hash; }

void retain(const MarkSet* s) { s->rc++; }

void release(const MarkSet* s) {
  if (--s->rc) return;
  const Schema* schema = s->items()[0]->type->schema;
  intern_remove(schema->set_table, s, s->hash);
  for (u32 i = 0; i < s->count; i++) release(s->items()[i]);
  mem_free((void*)s, sizeof(MarkSet) + (usize)s->count * sizeof(const Mark*));
}

// The interned set of marks (already sorted and valid). n == 0 gives the empty set (null).
static MarkSetRef set_intern(const Mark* const* marks, u32 n) {
  if (n == 0) return MarkSetRef();
  u64 h = set_hash(marks, n);
  const Schema* schema = marks[0]->type->schema;
  void* found = intern_find(schema->set_table, h, [&](void* p) {
    const MarkSet* s = (const MarkSet*)p;
    return s->hash == h && s->count == n && memcmp(s->items(), marks, n * sizeof(const Mark*)) == 0;
  });
  if (found) return MarkSetRef((const MarkSet*)found);
  MarkSet* s = (MarkSet*)mem_alloc(sizeof(MarkSet) + (usize)n * sizeof(const Mark*));
  s->rc = 1;
  s->count = n;
  s->hash = h;
  const Mark** items = (const Mark**)(s + 1);
  for (u32 i = 0; i < n; i++) {
    items[i] = marks[i];
    retain(marks[i]);
  }
  intern_insert(schema->set_table, s, h, set_hash_of);
  return MarkSetRef::adopt(s);
}

MarkSetRef mark_set_from(Slice<const Mark* const> marks) {
  if (marks.len == 0) return MarkSetRef();
  const Mark* sorted[64];
  ArenaScope scope(scratch());
  const Mark** buf = marks.len <= 64 ? sorted : arena_array<const Mark*>(scratch(), marks.len);
  u32 n = 0;
  for (const Mark* m : marks) {
    // Stable insertion by rank.
    u32 at = n;
    while (at > 0 && buf[at - 1]->type->rank > m->type->rank) {
      buf[at] = buf[at - 1];
      at--;
    }
    buf[at] = m;
    n++;
  }
  return set_intern(buf, n);
}

MarkSetRef add_to_set(const Mark* mark, const MarkSet* set) {
  IW_ASSERT(mark);
  if (!set) return set_intern(&mark, 1);
  u32 count = set->count;
  const Mark* const* items = set->items();
  for (u32 i = 0; i < count; i++) {
    const Mark* m = items[i];
    if (m == mark) return MarkSetRef(set);
    if (m->type->excludes(mark->type) && !mark->type->excludes(m->type)) return MarkSetRef(set);
  }
  const Mark* stack_buf[64];
  ArenaScope scope(scratch());
  const Mark** buf = count + 1 <= 64 ? stack_buf : arena_array<const Mark*>(scratch(), count + 1);
  u32 out_len = 0;
  bool placed = false;
  for (u32 i = 0; i < count; i++) {
    const Mark* m = items[i];
    if (mark->type->excludes(m->type)) continue;
    if (!placed && m->type->rank > mark->type->rank) {
      buf[out_len++] = mark;
      placed = true;
    }
    buf[out_len++] = m;
  }
  if (!placed) buf[out_len++] = mark;
  return set_intern(buf, out_len);
}

MarkSetRef remove_from_set(const Mark* mark, const MarkSet* set) {
  u32 n = set_count(set);
  for (u32 i = 0; i < n; i++) {
    if (set->items()[i] != mark) continue;
    const Mark* stack[64];
    ArenaScope scope(scratch());
    const Mark** out = n <= 64 ? stack : arena_array<const Mark*>(scratch(), n);
    u32 len = 0;
    for (u32 j = 0; j < n; j++)
      if (j != i) out[len++] = set->items()[j];
    return set_intern(out, len);
  }
  return MarkSetRef(set);
}

bool is_in_set(const Mark* mark, const MarkSet* set) {
  for (u32 i = 0, n = set_count(set); i < n; i++)
    if (set->items()[i] == mark) return true;
  return false;
}

const Mark* MarkType::is_in_set(const MarkSet* set) const {
  for (u32 i = 0, n = set_count(set); i < n; i++)
    if (set->items()[i]->type == this) return set->items()[i];
  return nullptr;
}

MarkSetRef MarkType::remove_from_set(const MarkSet* set) const {
  if (!is_in_set(set)) return MarkSetRef(set);
  u32 n = set->count;
  const Mark* stack[64];
  ArenaScope scope(scratch());
  const Mark** out = n <= 64 ? stack : arena_array<const Mark*>(scratch(), n);
  u32 len = 0;
  for (u32 j = 0; j < n; j++)
    if (set->items()[j]->type != this) out[len++] = set->items()[j];
  return set_intern(out, len);
}

MarkRef MarkType::create(const Attrs* a) const {
  if (!a) {
    if (instance) return MarkRef(instance);
    IW_CHECK(default_attrs || attrs.len == 0);
    return mark_intern(this, default_attrs);
  }
  return mark_intern(this, a);
}

}  // namespace iw::model
