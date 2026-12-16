// The columnar binary format and the chunked container (see binary.h).
#include "format/binary.h"
#include "codec/deflate.h"
#include "codec/inflate.h"

namespace iw::model {
Attrs* attrs_alloc(u32 count);
Value* attrs_values(Attrs* a);
}  // namespace iw::model

namespace iw::format {

using namespace model;

namespace {

constexpr u8 kBinaryMagic[4] = {'I', 'N', 'K', 'B'};
constexpr u8 kChunkMagic[4] = {'I', 'N', 'K', 'C'};
constexpr u64 kBinaryMaxBytes = (u64)1 << 30;  // decompressed size limit
constexpr u32 kBinaryMaxDepth = 400;           // node depth the loaders build (as the JSON loader)
constexpr u32 kBinaryNestLevels = 64;          // nested containers per path
constexpr u32 kBinaryValueDepth = 1024;        // value nesting (as the JSON parser; values are freed recursively)
constexpr u32 kBinaryInternMax = 256;          // shorter strings are interned per column
constexpr u32 kBinaryCompressMin = 64;         // smaller bodies are stored
constexpr u32 kBinaryColumns = 9;
constexpr f64 kBinaryMaxInt = 9007199254740992.0;  // 2^53

enum class BinaryTag : u8 { Null, False, True, Uint, NegInt, Float, String, StringRef, Array, Object, Undefined };

// Table entry flags.
constexpr u32 kEntryText = 1;
constexpr u32 kEntryDynamic = 2;  // a placeholder: its original JSON is a payload value
constexpr u32 kEntryInline = 4;   // a dynamic inline node (takes the marks it has now)
constexpr u32 kEntryFlags = 7;

enum class BinaryStatus : u8 { Ok, Invalid, Damaged };

// ---------------------------------------------------------------------------------------------
// Bytes

struct BinaryWriter {
  Array<u8> buf;

  IW_INLINE void byte(u8 b) { buf.push(b); }
  IW_INLINE void uint(u64 v) {
    buf.grow_for(buf.len + 10);
    u8* p = buf.data + buf.len;
    while (v >= 0x80) {
      *p++ = (u8)(v | 0x80);
      v >>= 7;
    }
    *p++ = (u8)v;
    buf.len = (u32)(p - buf.data);
  }
  void bytes(const void* p, usize n) { buf.append((const u8*)p, (u32)n); }
  void string(Str s) {
    uint(s.len());
    bytes(s.ptr, s.len());
  }
  void column(const BinaryWriter& c) {
    uint(c.buf.len);
    bytes(c.buf.data, c.buf.len);
  }
};

usize binary_uint_size(u64 v) {
  usize n = 1;
  while (v >= 0x80) {
    v >>= 7;
    n++;
  }
  return n;
}

// Bounds-checked reader: any read past the end (or a malformed varint) sets bad and returns zeros.
struct BinaryReader {
  const u8* p = nullptr;
  const u8* end = nullptr;
  bool bad = false;

  BinaryReader() = default;
  explicit BinaryReader(Str s) : p((const u8*)s.ptr), end((const u8*)s.ptr + s.len()) {}

  usize left() const { return (usize)(end - p); }
  bool done() const { return !bad && p == end; }
  IW_INLINE u8 byte() {
    if (p >= end) {
      bad = true;
      return 0;
    }
    return *p++;
  }
  IW_INLINE u64 uint() {
    u64 v = 0;
    for (u32 shift = 0; shift < 64; shift += 7) {
      if (p >= end) break;
      u8 b = *p++;
      v |= (u64)(b & 0x7F) << shift;
      if (!(b & 0x80)) return v;
    }
    bad = true;
    return 0;
  }
  IW_INLINE u32 uint32() {
    u64 v = uint();
    if (v > 0xFFFFFFFFu) {
      bad = true;
      return 0;
    }
    return (u32)v;
  }
  // A count of things that take at least each bytes apiece in what is left.
  u32 count(u32 each) {
    u32 n = uint32();
    if ((u64)n * each > left()) {
      bad = true;
      return 0;
    }
    return n;
  }
  bool take(usize n, Str* out) {
    if (n > left()) {
      bad = true;
      *out = Str();
      return false;
    }
    *out = Str((const char*)p, n);
    p += n;
    return true;
  }
  Str string() {
    Str s;
    take(uint(), &s);
    return s;
  }
};

Str binary_str(Slice<const u8> s) { return Str((const char*)s.data, s.len); }

// Names, keys and string values from the bytes: invalid UTF-8 reads as U+FFFD, as the JSON loader
// reads it (text has its own check, which takes the lenient path).
String binary_clean(Str s) {
  if (utf8_valid(s)) return String(s);
  String out;
  utf8_scrub(out, s);
  return out;
}
Value binary_string_value(Str s) { return utf8_valid(s) ? Value::string(s) : Value::string(binary_clean(s).str()); }

// Moves bytes into a String (no copy).
String binary_to_string(Array<u8>&& b) {
  b.push(0);
  String s;
  s.buf.data = (char*)b.data;
  s.buf.len = b.len;
  s.buf.cap = b.cap;
  b.data = nullptr;
  b.len = b.cap = 0;
  return s;
}

bool binary_deflate(const void* context, Slice<const u8> in, Array<u8>* out) {
  u32 level = (u32)(usize)context;
  codec::deflate(in, out, level ? level : 6);
  return true;
}

bool binary_inflate(const void*, Slice<const u8> in, usize size, Array<u8>* out) {
  // DEFLATE expands at most about 1032 times: reserve what the input can give, not what it claims.
  out->reserve((u32)min<u64>(size, (u64)in.len * 1032));
  usize used = 0;
  codec::InflateError e = codec::inflate(in, out, size, &used);
  return e == codec::InflateError::None && used == in.len;
}

// The compressors one codec or ChunkedDoc reads and writes frames with: the built-ins, then the
// registered ones. A handful at most, so a lookup is a short scan.
struct BinaryCompressors {
  Array<Compressor> all;
  Compressor writer;  // id 0: frames are stored

  explicit BinaryCompressors(const BinaryOptions& o) {
    all.push(kStoredCompressor);
    Compressor deflate = kDeflateCompressor;
    deflate.context = (const void*)(usize)(o.level ? o.level : 6);
    all.push(deflate);
    for (const Compressor& c : o.compressors) {
      if (c.id == kStoredCompressorId || c.id == kDeflateCompressorId)
        IW_PANIC("BinaryOptions::compressors: \"%.*s\" uses id %u, which is built in (stored or DEFLATE); give it an id from 2 to 255",
                 (int)c.name.len(), c.name.ptr, (u32)c.id);
      if (!c.compress || !c.decompress)
        IW_PANIC("BinaryOptions::compressors: \"%.*s\" (id %u) lacks compress or decompress; set both functions", (int)c.name.len(),
                 c.name.ptr, (u32)c.id);
      if (find(c.id))
        IW_PANIC("BinaryOptions::compressors: id %u is registered twice (\"%.*s\"); give each compressor its own id", (u32)c.id,
                 (int)c.name.len(), c.name.ptr);
      all.push(c);
    }
    const Compressor* w = find(o.compression);
    if (!w)
      IW_PANIC("BinaryOptions::compression: no compressor has id %u; add it to BinaryOptions::compressors or use 0 or 1",
               (u32)o.compression);
    writer = *w;
  }

  const Compressor* find(u8 id) const {
    for (const Compressor& c : all)
      if (c.id == id) return &c;
    return nullptr;
  }
};

// frame := compressor id, [raw size], body
void binary_frame(Array<u8>& out, Slice<const u8> body, const BinaryCompressors& cs) {
  const Compressor& c = cs.writer;
  if (c.id != kStoredCompressorId && body.len >= kBinaryCompressMin) {
    u32 mark = out.len;
    BinaryWriter w;
    w.buf = move(out);
    w.byte(c.id);
    w.uint(body.len);
    out = move(w.buf);
    u32 start = out.len;
    if (c.compress(c.context, body, &out) && out.len >= start && out.len - mark < body.len + 1) return;
    out.resize(mark);
  }
  out.push(kStoredCompressorId);
  out.append(body.data, (u32)body.len);
}

enum class BinaryUnframe : u8 { Ok, Damaged, Unknown };

// The body of a frame: in itself (stored) or decompressed into buf.
BinaryUnframe binary_unframe(Str in, const BinaryCompressors& cs, Array<u8>& buf, Str* body) {
  BinaryReader r(in);
  u8 id = r.byte();
  if (r.bad) return BinaryUnframe::Damaged;
  if (id == kStoredCompressorId) {
    *body = Str((const char*)r.p, r.left());
    return BinaryUnframe::Ok;
  }
  const Compressor* c = cs.find(id);
  if (!c) return BinaryUnframe::Unknown;
  u64 size = r.uint();
  if (r.bad || size > kBinaryMaxBytes) return BinaryUnframe::Damaged;
  buf.clear();
  if (!c->decompress(c->context, Slice<const u8>(r.p, r.left()), (usize)size, &buf) || buf.len != size) return BinaryUnframe::Damaged;
  *body = binary_str(buf.slice());
  return BinaryUnframe::Ok;
}

// ---------------------------------------------------------------------------------------------
// Tagged values

// Same value, bit for bit and in member order (Value's == ignores member order and the sign of 0).
bool binary_same_value(const Value& a, const Value& b) {
  if (a.kind != b.kind) return false;
  switch (a.kind) {
    case ValueKind::Null: return true;
    case ValueKind::Bool: return a.b == b.b;
    case ValueKind::Number: return memcmp(&a.num, &b.num, sizeof(f64)) == 0;
    case ValueKind::String: return a.heap == b.heap || a.str() == b.str();
    case ValueKind::Array: {
      if (a.heap == b.heap) return true;
      Slice<const Value> x = a.items(), y = b.items();
      if (x.len != y.len) return false;
      for (usize i = 0; i < x.len; i++)
        if (!binary_same_value(x[i], y[i])) return false;
      return true;
    }
    case ValueKind::Object: {
      if (a.heap == b.heap) return true;
      Slice<const ValueMember> x = a.members(), y = b.members();
      if (x.len != y.len) return false;
      for (usize i = 0; i < x.len; i++)
        if (x[i].key.str() != y[i].key.str() || !binary_same_value(x[i].value, y[i].value)) return false;
      return true;
    }
  }
  return false;
}

struct BinaryValueWriter {
  BinaryWriter out;
  HashMap<Str, u32> interned;  // strings point into values the writer's caller keeps alive
  u32 next = 0;

  void string(Str s) {
    if (s.len() < kBinaryInternMax) {
      if (const u32* at = interned.find(s)) {
        out.byte((u8)BinaryTag::StringRef);
        out.uint(*at);
        return;
      }
      interned.set(s, next++);
    }
    out.byte((u8)BinaryTag::String);
    out.string(s);
  }
  void key(Str s) {
    if (s.len() < kBinaryInternMax) {
      if (const u32* at = interned.find(s)) {
        out.uint(*at + 1);
        return;
      }
      interned.set(s, next++);
    }
    out.uint(0);
    out.string(s);
  }
  void number(f64 n) {
    u64 bits;
    memcpy(&bits, &n, sizeof(bits));
    bool negative = (bits >> 63) != 0;
    if (!negative && n <= kBinaryMaxInt && (f64)(u64)n == n) {
      out.byte((u8)BinaryTag::Uint);
      out.uint((u64)n);
    } else if (negative && n < 0 && n >= -kBinaryMaxInt && (f64)(u64)-n == -n) {
      out.byte((u8)BinaryTag::NegInt);
      out.uint((u64)-n);
    } else {
      out.byte((u8)BinaryTag::Float);
      out.bytes(&bits, sizeof(bits));
    }
  }
  void value(const Value& v) {
    switch (v.kind) {
      case ValueKind::Null: out.byte((u8)BinaryTag::Null); break;
      case ValueKind::Bool: out.byte((u8)(v.b ? BinaryTag::True : BinaryTag::False)); break;
      case ValueKind::Number: number(v.num); break;
      case ValueKind::String: string(v.str()); break;
      case ValueKind::Array: {
        Slice<const Value> items = v.items();
        out.byte((u8)BinaryTag::Array);
        out.uint(items.len);
        for (const Value& item : items) value(item);
        break;
      }
      case ValueKind::Object: {
        Slice<const ValueMember> members = v.members();
        out.byte((u8)BinaryTag::Object);
        out.uint(members.len);
        for (const ValueMember& m : members) {
          key(m.key.str());
          value(m.value);
        }
        break;
      }
    }
  }
  void undefined() { out.byte((u8)BinaryTag::Undefined); }
};

// Reads tagged values without recursion (nesting depth costs no native stack).
struct BinaryValueReader {
  BinaryReader in;
  Array<Value> interned;
  Array<Value> stack;  // open containers' items (objects: key, value pairs)
  struct Frame {
    bool object;
    u32 left;
    u32 start;
  };
  Array<Frame> frames;
  Array<ValueMember> members;

  bool key(Value* out) {
    u32 k = in.uint32();
    if (in.bad) return false;
    if (k == 0) {
      Str s = in.string();
      if (in.bad) return false;
      *out = binary_string_value(s);
      if (s.len() < kBinaryInternMax) interned.push(*out);
      return true;
    }
    if (k - 1 >= interned.len) return false;
    *out = interned[k - 1];
    return true;
  }

  // One value. The Undefined tag is accepted at the top when undefined is given (it is set).
  bool read(Value* out, bool* undefined = nullptr) {
    if (undefined) *undefined = false;
    frames.clear();
    stack.clear();
    for (;;) {
      if (frames.len && frames.last().object) {
        Value k;
        if (!key(&k)) return false;
        stack.push(move(k));
      }
      Value v;
      switch ((BinaryTag)in.byte()) {
        case BinaryTag::Null: break;
        case BinaryTag::False: v = Value(false); break;
        case BinaryTag::True: v = Value(true); break;
        case BinaryTag::Uint: {
          u64 n = in.uint();
          if (n > (u64)kBinaryMaxInt) return false;
          v = Value((f64)n);
          break;
        }
        case BinaryTag::NegInt: {
          u64 n = in.uint();
          if (n == 0 || n > (u64)kBinaryMaxInt) return false;
          v = Value(-(f64)n);
          break;
        }
        case BinaryTag::Float: {
          Str s;
          if (!in.take(sizeof(f64), &s)) return false;
          f64 n;
          memcpy(&n, s.ptr, sizeof(n));
          v = Value(n);
          break;
        }
        case BinaryTag::String: {
          Str s = in.string();
          if (in.bad) return false;
          v = binary_string_value(s);
          if (s.len() < kBinaryInternMax) interned.push(v);
          break;
        }
        case BinaryTag::StringRef: {
          u32 k = in.uint32();
          if (in.bad || k >= interned.len) return false;
          v = interned[k];
          break;
        }
        case BinaryTag::Array: {
          u32 n = in.count(1);
          if (in.bad) return false;
          if (n) {
            if (frames.len >= kBinaryValueDepth) return false;
            frames.push({false, n, stack.len});
            continue;
          }
          v = Value::array({});
          break;
        }
        case BinaryTag::Object: {
          u32 n = in.count(2);
          if (in.bad) return false;
          if (n) {
            if (frames.len >= kBinaryValueDepth) return false;
            frames.push({true, n, stack.len});
            continue;
          }
          v = Value::object({});
          break;
        }
        case BinaryTag::Undefined:
          if (!undefined || frames.len) return false;
          *undefined = true;
          *out = Value();
          return true;
        default: return false;
      }
      if (in.bad) return false;
      for (;;) {
        if (!frames.len) {
          *out = move(v);
          return true;
        }
        stack.push(move(v));
        Frame& f = frames.last();
        if (--f.left) break;
        u32 start = f.start;
        bool object = f.object;
        frames.pop();
        if (!object) {
          v = Value::array(Slice<const Value>(stack.data + start, stack.len - start));
        } else {
          members.clear();
          for (u32 i = start; i + 1 < stack.len; i += 2) members.push({move(stack[i]), move(stack[i + 1])});
          value_members_unique(members);
          v = Value::object(members.slice());
          members.clear();
        }
        stack.resize(start);
      }
    }
  }
};

bool binary_value_ok(const AttrDef& def, const Value& v) { return def.validate == 0 || (def.validate & (1u << (u32)v.kind)) != 0; }

u32 binary_placeholder_version(const Value& v) {
  f64 n = v.number_or(1);
  return n >= 1 && n < 4294967296.0 ? (u32)n : 1;
}

// ---------------------------------------------------------------------------------------------
// Tables: the types sections refer to by index

struct BinaryEntry {
  String name;
  u32 flags = 0;
  Array<String> attrs;
  const void* type = nullptr;  // the schema's NodeType or MarkType (set by compatible)
};

struct BinaryTables {
  Array<BinaryEntry> nodes;
  Array<BinaryEntry> marks;
  Array<String> version_names;
  Array<u32> version_values;
  // Lookups by name (keys point into the names above), so untrusted counts cost linear time.
  HashMap<Str, u32> version_index;
  HashMap<Str, u32> dynamic_index[3];  // marks, block nodes, inline nodes
  u32 dynamic_upto[2] = {};            // marks, nodes: entries indexed so far
  // Writing: entry index + 1 by NodeType::index and MarkType::rank (0: none yet).
  Array<u32> node_ids;
  Array<u32> mark_ids;

  void clear() {
    nodes.clear();
    marks.clear();
    version_names.clear();
    version_values.clear();
    version_index.clear();
    for (HashMap<Str, u32>& m : dynamic_index) m.clear();
    dynamic_upto[0] = dynamic_upto[1] = 0;
    node_ids.clear();
    mark_ids.clear();
  }

  // Ready to write for schema: its type versions, no entries yet.
  void start(const Schema* schema) {
    clear();
    Array<TypeVersion> current;
    type_versions(schema, current);
    for (const TypeVersion& v : current) set_version(v.name, v.version);
    node_ids.resize((u32)schema->nodes.len);
    mark_ids.resize((u32)schema->marks.len);
  }

  void set_version(Str name, u32 version) {
    if (u32* i = version_index.find(name)) {
      version_values[*i] = version;
      return;
    }
    version_names.push(String(name));
    version_values.push(version);
    version_index.set(version_names.last().str(), version_names.len - 1);
  }

  void versions(Array<TypeVersion>& out) const {
    for (u32 i = 0; i < version_names.len; i++) out.push({version_names[i].str(), version_values[i]});
  }

  template<typename T> static u32 add(Array<BinaryEntry>& list, const T* type) {
    BinaryEntry& e = list.emplace();
    e.name = String(type->name);
    for (const AttrDef& d : type->attrs) e.attrs.push(String(d.name));
    e.type = type;
    return list.len - 1;
  }

  u32 node_entry(const NodeType* t) {
    u32& id = node_ids[t->index];
    if (!id) {
      id = add(nodes, t) + 1;
      if (t->is_text) nodes.last().flags = kEntryText;
    }
    return id - 1;
  }
  u32 mark_entry(const MarkType* t) {
    u32& id = mark_ids[(u32)t->rank];
    if (!id) id = add(marks, t) + 1;
    return id - 1;
  }
  // The placeholder entry for name (marks: flags kEntryDynamic; nodes: also kEntryInline or not).
  u32 dynamic(bool node, Str name, u32 flags) {
    Array<BinaryEntry>& list = node ? nodes : marks;
    u32& upto = dynamic_upto[node];
    auto index_of = [&](u32 entry_flags) -> HashMap<Str, u32>& { return dynamic_index[node ? 1 + !!(entry_flags & kEntryInline) : 0]; };
    for (; upto < list.len; upto++)
      if (list[upto].flags & kEntryDynamic) {
        bool added = false;
        u32& at = index_of(list[upto].flags).get_or_add(list[upto].name.str(), &added);
        if (added) at = upto;
      }
    if (u32* i = index_of(flags).find(name)) return *i;
    BinaryEntry& e = list.emplace();
    e.name = String(name);
    e.flags = flags;
    return list.len - 1;
  }

  static void write_list(BinaryWriter& w, const Array<BinaryEntry>& list) {
    w.uint(list.len);
    for (const BinaryEntry& e : list) {
      w.string(e.name.str());
      w.uint(e.flags);
      w.uint(e.attrs.len);
      for (const String& a : e.attrs) w.string(a.str());
    }
  }
  void write(BinaryWriter& w) const {
    w.uint(version_names.len);
    for (u32 i = 0; i < version_names.len; i++) {
      w.string(version_names[i].str());
      w.uint(version_values[i]);
    }
    write_list(w, nodes);
    write_list(w, marks);
  }

  static bool read_list(BinaryReader& r, Array<BinaryEntry>& list, u32 allowed) {
    u32 n = r.count(3);
    for (u32 i = 0; i < n && !r.bad; i++) {
      BinaryEntry& e = list.emplace();
      e.name = binary_clean(r.string());
      e.flags = r.uint32();
      u32 na = r.count(1);
      if ((e.flags & ~allowed) || ((e.flags & kEntryInline) && !(e.flags & kEntryDynamic))) return false;
      if ((e.flags & (kEntryText | kEntryDynamic)) && na) return false;
      if ((e.flags & kEntryText) && (e.flags & kEntryDynamic)) return false;
      for (u32 k = 0; k < na && !r.bad; k++) e.attrs.push(binary_clean(r.string()));
    }
    return !r.bad;
  }
  bool read(Str bytes) {
    clear();
    BinaryReader r(bytes);
    u32 nv = r.count(2);
    for (u32 i = 0; i < nv && !r.bad; i++) {
      String name = binary_clean(r.string());
      u32 v = r.uint32();
      if (!r.bad) set_version(name.str(), v);
    }
    return !r.bad && read_list(r, nodes, kEntryFlags) && read_list(r, marks, kEntryDynamic) && r.done();
  }

  // The saved version of a type (1 when not listed).
  u32 version_of(Str name) const {
    const u32* i = version_index.find(name);
    return i ? version_values[*i] : 1;
  }

  template<typename T> bool same_attrs(const BinaryEntry& e, const T* t) const {
    if (e.attrs.len != t->attrs.len) return false;
    for (u32 i = 0; i < e.attrs.len; i++)
      if (e.attrs[i].str() != t->attrs[i].name) return false;
    return true;
  }

  // Whether sections can be built straight into schema's types: every entry names a type of the
  // schema with the same version and attributes, and none is a placeholder. Resolves entry types
  // and the writing maps.
  bool compatible(const Schema* schema) {
    node_ids.clear();
    node_ids.resize((u32)schema->nodes.len);
    mark_ids.clear();
    mark_ids.resize((u32)schema->marks.len);
    for (u32 i = 0; i < nodes.len; i++) {
      BinaryEntry& e = nodes[i];
      if (e.flags & kEntryDynamic) return false;
      const NodeType* t = schema->node_type(e.name.str());
      if (!t || t->is_text != ((e.flags & kEntryText) != 0) || version_of(t->name) != t->version) return false;
      if (!same_attrs(e, t) || node_ids[t->index]) return false;
      if (t->name == kUnknownBlock || t->name == kUnknownInline) return false;
      e.type = t;
      node_ids[t->index] = i + 1;
    }
    for (u32 i = 0; i < marks.len; i++) {
      BinaryEntry& e = marks[i];
      if (e.flags & kEntryDynamic) return false;
      const MarkType* t = schema->mark_type(e.name.str());
      if (!t || version_of(t->name) != t->version || !same_attrs(e, t) || mark_ids[(u32)t->rank]) return false;
      if (t->name == kUnknownMark) return false;
      e.type = t;
      mark_ids[(u32)t->rank] = i + 1;
    }
    return true;
  }
};

// ---------------------------------------------------------------------------------------------
// Sections

struct BinaryAttrEntry {
  const NodeType* type;
  const Attrs* attrs;
};

struct BinarySectionWriter {
  const Schema* schema = nullptr;
  BinaryTables* tables = nullptr;
  const NodeType* unknown_block = nullptr;
  const NodeType* unknown_inline = nullptr;

  u32 top_count = 0;
  u32 attr_count = 0;
  u32 mark_count = 0;
  u32 set_count = 0;
  BinaryWriter structure, marks, attrs, lengths, text, sets;
  BinaryValueWriter payload, attrdict, markdict;
  HashMap<const Attrs*, u32> attr_ids;
  HashMap<u64, u32> attr_hashes;
  Array<BinaryAttrEntry> attr_entries;
  HashMap<const Mark*, u32> mark_ids;
  HashMap<const MarkSet*, u32> set_ids;

  BinarySectionWriter(const Schema* s, BinaryTables* t) : schema(s), tables(t) {
    unknown_block = s->node_type(kUnknownBlock);
    unknown_inline = s->node_type(kUnknownInline);
  }

  u32 mark_id(const Mark* m) {
    if (const u32* at = mark_ids.find(m)) return *at;
    if (is_unknown_mark(m)) {
      const Value& json = m->attr("json");
      u32 v = binary_placeholder_version(m->attr("version"));
      if (v != 1) tables->set_version(json.get("type").str(), v);
      bool object = json.kind == ValueKind::Object;
      markdict.out.uint(tables->dynamic(false, object ? json.get("type").str() : m->type->name, kEntryDynamic));
      markdict.value(object ? json : Value());
    } else {
      const MarkType* t = m->type;
      markdict.out.uint(tables->mark_entry(t));
      for (u32 i = 0; i < t->attrs.len; i++) {
        const AttrDef& d = t->attrs[i];
        const Value& v = m->attrs ? (*m->attrs)[i] : d.default_value;
        if (d.has_default && binary_same_value(v, d.default_value)) markdict.undefined();
        else markdict.value(v);
      }
    }
    mark_ids.set(m, mark_count);
    return mark_count++;
  }

  u32 set_id(const MarkSet* s) {
    if (!s) return 0;
    if (const u32* at = set_ids.find(s)) return *at;
    // mark_id writes only the mark dictionary, so the ids go straight into the set column.
    sets.uint(s->count);
    for (u32 i = 0; i < s->count; i++) sets.uint(mark_id((*s)[i]));
    set_ids.set(s, ++set_count);
    return set_count;
  }

  u32 attr_id(const NodeType* t, const Attrs* a) {
    if (!a || a == t->default_attrs) return 0;
    if (const u32* at = attr_ids.find(a)) return *at;
    u64 h = hash_u64(t->index);
    bool all_default = true;
    for (u32 i = 0; i < t->attrs.len; i++) {
      const AttrDef& d = t->attrs[i];
      const Value& v = (*a)[i];
      h = hash_combine(h, hash_value(v));
      if (!d.has_default || !binary_same_value(v, d.default_value)) all_default = false;
    }
    u32 id = 0;
    if (!all_default) {
      const u32* at = attr_hashes.find(h);
      bool same = false;
      if (at) {
        const BinaryAttrEntry& e = attr_entries[*at - 1];
        same = e.type == t;
        for (u32 i = 0; same && i < t->attrs.len; i++) same = binary_same_value((*e.attrs)[i], (*a)[i]);
      }
      if (same) {
        id = *at;
      } else {
        attrdict.out.uint(tables->node_entry(t));
        for (u32 i = 0; i < t->attrs.len; i++) {
          const AttrDef& d = t->attrs[i];
          const Value& v = (*a)[i];
          if (d.has_default && binary_same_value(v, d.default_value)) attrdict.undefined();
          else attrdict.value(v);
        }
        attr_entries.push({t, a});
        id = ++attr_count;
        if (!at) attr_hashes.set(h, id);
      }
    }
    attr_ids.set(a, id);
    return id;
  }

  void placeholder(const Node* n) {
    const Value& json = n->attr("json");
    u32 v = binary_placeholder_version(n->attr("version"));
    if (v != 1) tables->set_version(json.get("type").str(), v);
    bool object = json.kind == ValueKind::Object;
    u32 flags = kEntryDynamic | (n->is_inline() ? kEntryInline : 0);
    structure.uint(tables->dynamic(true, object ? json.get("type").str() : n->type->name, flags));
    marks.uint(set_id(n->marks));
    payload.value(object ? json : Value());
  }

  void children(const Chunk* c) {
    if (c->height) {
      for (u32 k = 0; k < c->width; k++) children(c->kids()[k]);
      return;
    }
    const Node* const* items = c->items();
    for (u32 i = 0; i < c->width; i++) node(items[i], false);
  }

  void node(const Node* n, bool nested) {
    const NodeType* t = n->type;
    if (t == unknown_block || t == unknown_inline) {
      placeholder(n);
      return;
    }
    structure.uint(tables->node_entry(t));
    marks.uint(set_id(n->marks));
    if (t->is_text) {
      Str s = n->text();
      lengths.uint(s.len());
      text.bytes(s.ptr, s.len());
      return;
    }
    if (t->attrs.len) attrs.uint(attr_id(t, n->attrs_));
    structure.uint((u64)n->child_count() * 2 + (nested ? 1 : 0));
    if (!nested && n->content_.root) children(n->content_.root);
  }

  // A top node; nested: its children are stored elsewhere (a nested container).
  void top(const Node* n, bool nested) {
    top_count++;
    node(n, nested);
  }

  const BinaryWriter* column(u32 i) const {
    switch (i) {
      case 0: return &structure;
      case 1: return &marks;
      case 2: return &attrs;
      case 3: return &payload.out;
      case 4: return &lengths;
      case 5: return &text;
      case 6: return &attrdict.out;
      case 7: return &markdict.out;
      default: return &sets;
    }
  }

  usize size() const {
    usize n = binary_uint_size(top_count) + binary_uint_size(attr_count) + binary_uint_size(mark_count) + binary_uint_size(set_count);
    for (u32 i = 0; i < kBinaryColumns; i++) n += binary_uint_size(column(i)->buf.len) + column(i)->buf.len;
    return n;
  }

  void finish(BinaryWriter& out) const {
    out.buf.reserve((u32)(out.buf.len + size()));
    out.uint(top_count);
    out.uint(attr_count);
    out.uint(mark_count);
    out.uint(set_count);
    for (u32 i = 0; i < kBinaryColumns; i++) out.column(*column(i));
  }
};

struct BinarySection {
  u32 top = 0, attr_count = 0, mark_count = 0, set_count = 0;
  usize size = 0;
  BinaryReader structure, marks, attrs, payload, lengths, text, attrdict, markdict, sets;

  bool parse(Str bytes) {
    size = bytes.len();
    BinaryReader r(bytes);
    top = r.uint32();
    attr_count = r.uint32();
    mark_count = r.uint32();
    set_count = r.uint32();
    BinaryReader* cols[kBinaryColumns] = {&structure, &marks, &attrs, &payload, &lengths, &text, &attrdict, &markdict, &sets};
    for (BinaryReader* c : cols) {
      Str s;
      r.take(r.uint(), &s);
      *c = BinaryReader(s);
    }
    // Every node, dictionary entry and set takes at least a byte of its column.
    return r.done() && top <= structure.left() && attr_count <= attrdict.left() && mark_count <= markdict.left() &&
           set_count <= sets.left();
  }

  bool consumed() const {
    return structure.done() && marks.done() && attrs.done() && payload.done() && lengths.done() && text.done() && attrdict.done() &&
           markdict.done() && sets.done();
  }
};

// Children of a nested node, by its index among the section's top nodes.
using BinaryNestedNodes = BinaryStatus (*)(void* ctx, u32 local, u32 depth, Fragment* out);

// Builds nodes straight from a section whose tables are compatible with the schema. Any data the
// schema would not accept as is (invalid attributes or content, bad UTF-8) gives Invalid, so the
// caller can take the lenient path; malformed data gives Damaged.
struct BinaryFastReader {
  const Schema* schema;
  const BinaryTables* tables;
  BinarySection* sec;
  BinaryNestedNodes nested = nullptr;
  void* ctx = nullptr;
  BinaryStatus status = BinaryStatus::Ok;
  BinaryValueReader values;
  Array<AttrsRef> attr_sets;
  Array<const NodeType*> attr_types;
  Array<MarkRef> mark_list;
  Array<MarkSetRef> set_list;
  Array<NodeRef> stack;
  MarkFit fit;  // checks each shared mark set once per parent type, not once per node

  BinaryFastReader(const Schema* s, const BinaryTables* t, BinarySection* section) : schema(s), tables(t), sec(section) {}
  BinaryFastReader(const BinaryFastReader&) = delete;

  bool fail(BinaryStatus s) {
    status = s;
    return false;
  }

  template<typename T> bool attrs(const T* type, Slice<const AttrDef> defs, AttrsRef* out) {
    *out = AttrsRef();
    if (!defs.len) return true;
    Attrs* a = attrs_alloc((u32)defs.len);
    AttrsRef ref = AttrsRef::adopt(a);
    Value* vals = attrs_values(a);
    bool all_default = type->default_attrs != nullptr;
    for (u32 i = 0; i < defs.len; i++) {
      const AttrDef& d = defs[i];
      bool undefined = false;
      Value v;
      if (!values.read(&v, &undefined)) return fail(BinaryStatus::Damaged);
      if (undefined) {
        if (!d.has_default) return fail(BinaryStatus::Invalid);
        vals[i] = d.default_value;
        continue;
      }
      if (!binary_value_ok(d, v)) return fail(BinaryStatus::Invalid);
      if (all_default && !(d.has_default && binary_same_value(v, d.default_value))) all_default = false;
      vals[i] = move(v);
    }
    *out = all_default ? AttrsRef(type->default_attrs) : move(ref);
    return true;
  }

  bool dictionaries() {
    values.in = sec->markdict;
    mark_list.reserve(sec->mark_count);
    for (u32 i = 0; i < sec->mark_count; i++) {
      u32 id = values.in.uint32();
      if (values.in.bad || id >= tables->marks.len) return fail(BinaryStatus::Damaged);
      const MarkType* t = (const MarkType*)tables->marks[id].type;
      AttrsRef a;
      if (!attrs(t, t->attrs, &a)) return false;
      mark_list.push(t->create(a.get()));
    }
    if (!values.in.done()) return fail(BinaryStatus::Damaged);
    sec->markdict = values.in;

    set_list.reserve(sec->set_count);
    MarkSetBuilder builder;
    for (u32 i = 0; i < sec->set_count; i++) {
      u32 n = sec->sets.count(1);
      // Large sets in linear time (the same set add_to_set gives).
      bool large = n >= 8;
      MarkSetRef s;
      for (u32 k = 0; k < n; k++) {
        u32 m = sec->sets.uint32();
        if (sec->sets.bad || m >= mark_list.len) return fail(BinaryStatus::Damaged);
        if (large) builder.add(mark_list[m].get());
        else s = add_to_set(mark_list[m].get(), s.get());
      }
      if (sec->sets.bad) return fail(BinaryStatus::Damaged);
      set_list.push(large ? builder.finish() : move(s));
    }
    if (!sec->sets.done()) return fail(BinaryStatus::Damaged);

    values = BinaryValueReader();
    values.in = sec->attrdict;
    attr_sets.reserve(sec->attr_count);
    for (u32 i = 0; i < sec->attr_count; i++) {
      u32 id = values.in.uint32();
      if (values.in.bad || id >= tables->nodes.len || (tables->nodes[id].flags & kEntryText)) return fail(BinaryStatus::Damaged);
      const NodeType* t = (const NodeType*)tables->nodes[id].type;
      AttrsRef a;
      if (!attrs(t, t->attrs, &a)) return false;
      attr_sets.push(move(a));
      attr_types.push(t);
    }
    if (!values.in.done()) return fail(BinaryStatus::Damaged);
    sec->attrdict = values.in;
    return true;
  }

  // Reads one node onto stack. top: its index among the top nodes (-1 below the top).
  bool node(u32 depth, i64 top) {
    BinarySection& s = *sec;
    u32 id = s.structure.uint32();
    u32 set = s.marks.uint32();
    if (s.structure.bad || s.marks.bad || id >= tables->nodes.len || set > set_list.len) return fail(BinaryStatus::Damaged);
    const BinaryEntry& e = tables->nodes[id];
    const NodeType* t = (const NodeType*)e.type;
    const MarkSet* marks = set ? set_list[set - 1].get() : nullptr;
    if (e.flags & kEntryText) {
      Str text;
      if (!s.text.take(s.lengths.uint(), &text) || s.lengths.bad) return fail(BinaryStatus::Damaged);
      if (!text.len() || !utf8_valid(text)) return fail(BinaryStatus::Invalid);
      stack.push(text_node(schema, text, marks));
      return true;
    }
    const Attrs* a = nullptr;
    if (e.attrs.len) {
      u32 aid = s.attrs.uint32();
      if (s.attrs.bad || aid > attr_sets.len) return fail(BinaryStatus::Damaged);
      if (aid == 0) {
        if (!t->default_attrs) return fail(BinaryStatus::Invalid);
        a = t->default_attrs;
      } else {
        if (attr_types[aid - 1] != t) return fail(BinaryStatus::Damaged);
        a = attr_sets[aid - 1].get();
      }
    }
    u64 word = s.structure.uint();
    if (s.structure.bad || (word >> 1) > 0xFFFFFFFFu) return fail(BinaryStatus::Damaged);
    u32 count = (u32)(word >> 1);
    Fragment content;
    if (word & 1) {
      if (top < 0 || !nested) return fail(BinaryStatus::Damaged);
      BinaryStatus r = nested(ctx, (u32)top, depth + 1, &content);
      if (r != BinaryStatus::Ok) return fail(r);
      if ((u32)content.child_count() != count) return fail(BinaryStatus::Invalid);
    } else if (count) {
      if (count > s.structure.left()) return fail(BinaryStatus::Damaged);
      if (t->is_leaf || depth >= kBinaryMaxDepth) return fail(BinaryStatus::Invalid);
      u32 base = stack.len;
      for (u32 i = 0; i < count; i++)
        if (!node(depth + 1, -1)) return false;
      content = Fragment::from_array(Slice<const Node* const>((const Node* const*)stack.data + base, count));
      stack.resize(base);
    }
    if (!fit.valid_content(t, content)) return fail(BinaryStatus::Invalid);
    stack.push(t->create(a, &content, marks));
    return true;
  }

  // Reads the section's top nodes onto stack.
  bool read(u32 depth) {
    if (!dictionaries()) return false;
    stack.reserve(sec->top);
    for (u32 i = 0; i < sec->top; i++)
      if (!node(depth, i)) return false;
    if (!sec->consumed()) return fail(BinaryStatus::Damaged);
    return true;
  }
};

// Children of a nested node as JSON, by its index among the section's top nodes.
using BinaryNestedJson = bool (*)(void* ctx, u32 local, u32 depth, json::Value* out);

json::Value binary_json_str(Str s) {
  json::Value v;
  v.type = json::Type::String;
  v.len = (u32)s.len();
  v.str = s.ptr;
  return v;
}

// Reads a section as node JSON (what the JSON format holds for the same content), for the lenient
// loader. Strings point into the section and the tables, which must outlive the result.
struct BinaryJsonReader {
  const BinaryTables* tables;
  BinarySection* sec;
  Arena& arena;
  BinaryNestedJson nested = nullptr;
  void* ctx = nullptr;
  BinaryValueReader payload;
  Array<json::Value> attr_sets;
  Array<u32> attr_types;
  Array<json::Value> mark_list;
  Array<json::Value> set_list;
  Array<json::Value> stack;
  Array<json::Member> members;

  BinaryJsonReader(const BinaryTables* t, BinarySection* s, Arena& a) : tables(t), sec(s), arena(a) {}
  BinaryJsonReader(const BinaryJsonReader&) = delete;

  json::Value object(Slice<const json::Member> m) { return json::make_object(arena, m); }

  // Defined attribute values of entry e as an object.
  bool attrs(BinaryValueReader& r, const BinaryEntry& e, json::Value* out) {
    Array<json::Member> list;
    for (const String& name : e.attrs) {
      bool undefined = false;
      Value v;
      if (!r.read(&v, &undefined)) return false;
      if (!undefined) list.push({name.str(), value_to_dom(v, arena)});
    }
    *out = object(list.slice());
    return true;
  }

  bool dictionaries() {
    BinaryValueReader r;
    r.in = sec->markdict;
    for (u32 i = 0; i < sec->mark_count; i++) {
      u32 id = r.in.uint32();
      if (r.in.bad || id >= tables->marks.len) return false;
      const BinaryEntry& e = tables->marks[id];
      if (e.flags & kEntryDynamic) {
        Value v;
        if (!r.read(&v)) return false;
        json::Member type = {"type", binary_json_str(e.name.str())};
        mark_list.push(v.kind == ValueKind::Object ? value_to_dom(v, arena) : object({&type, 1}));
        continue;
      }
      json::Member m[2] = {{"type", binary_json_str(e.name.str())}, {}};
      u32 n = 1;
      if (e.attrs.len) {
        m[1].key = "attrs";
        if (!attrs(r, e, &m[1].value)) return false;
        n = 2;
      }
      mark_list.push(object({m, n}));
    }
    if (!r.in.done()) return false;
    sec->markdict = r.in;
    for (u32 i = 0; i < sec->set_count; i++) {
      u32 n = sec->sets.count(1);
      Array<json::Value> items;
      for (u32 k = 0; k < n; k++) {
        u32 m = sec->sets.uint32();
        if (sec->sets.bad || m >= mark_list.len) return false;
        items.push(mark_list[m]);
      }
      if (sec->sets.bad) return false;
      set_list.push(json::make_array(arena, items.slice()));
    }
    if (!sec->sets.done()) return false;
    BinaryValueReader d;
    d.in = sec->attrdict;
    for (u32 i = 0; i < sec->attr_count; i++) {
      u32 id = d.in.uint32();
      if (d.in.bad || id >= tables->nodes.len || (tables->nodes[id].flags & (kEntryText | kEntryDynamic))) return false;
      json::Value v;
      if (!attrs(d, tables->nodes[id], &v)) return false;
      attr_sets.push(v);
      attr_types.push(id);
    }
    if (!d.in.done()) return false;
    sec->attrdict = d.in;
    payload.in = sec->payload;
    return true;
  }

  // Consumes count nodes (and their subtrees) without building them.
  bool skip(u64 count) {
    BinarySection& s = *sec;
    while (count) {
      count--;
      u32 id = s.structure.uint32();
      u32 set = s.marks.uint32();
      if (s.structure.bad || s.marks.bad || id >= tables->nodes.len || set > set_list.len) return false;
      const BinaryEntry& e = tables->nodes[id];
      if (e.flags & kEntryText) {
        Str text;
        if (!s.text.take(s.lengths.uint(), &text) || s.lengths.bad) return false;
      } else if (e.flags & kEntryDynamic) {
        Value v;
        if (!payload.read(&v)) return false;
      } else {
        if (e.attrs.len) {
          u32 aid = s.attrs.uint32();
          if (s.attrs.bad || aid > attr_sets.len || (aid && attr_types[aid - 1] != id)) return false;
        }
        u64 word = s.structure.uint();
        if (s.structure.bad || (word & 1)) return false;
        count += word >> 1;
        if (count > s.structure.left()) return false;
      }
    }
    return true;
  }

  bool node(u32 depth, i64 top, json::Value* out) {
    BinarySection& s = *sec;
    u32 id = s.structure.uint32();
    u32 set = s.marks.uint32();
    if (s.structure.bad || s.marks.bad || id >= tables->nodes.len || set > set_list.len) return false;
    const BinaryEntry& e = tables->nodes[id];
    json::Member m[4];
    u32 n = 0;
    m[n++] = {"type", binary_json_str(e.name.str())};
    if (e.flags & kEntryText) {
      Str text;
      if (!s.text.take(s.lengths.uint(), &text) || s.lengths.bad) return false;
      // Bad UTF-8 reads as U+FFFD, as in names and values (the fast path rejects it).
      m[n++] = {"text", utf8_valid(text) ? binary_json_str(text) : json::make_string(arena, binary_clean(text).str())};
    } else if (e.flags & kEntryDynamic) {
      Value v;
      if (!payload.read(&v)) return false;
      if (v.kind == ValueKind::Object) {
        if (!(e.flags & kEntryInline)) {
          *out = value_to_dom(v, arena);
          return true;
        }
        // An inline placeholder takes the marks it has now (as the JSON writer does).
        Array<json::Member> list;
        for (const ValueMember& vm : v.members())
          if (vm.key.str() != Str("marks")) list.push({json::make_string(arena, vm.key.str()).string(), value_to_dom(vm.value, arena)});
        if (set) list.push({"marks", set_list[set - 1]});
        *out = object(list.slice());
        return true;
      }
      *out = object({m, n});
      return true;
    } else {
      if (e.attrs.len) {
        u32 aid = s.attrs.uint32();
        if (s.attrs.bad || aid > attr_sets.len) return false;
        if (aid) {
          if (attr_types[aid - 1] != id) return false;
          m[n++] = {"attrs", attr_sets[aid - 1]};
        }
      }
      u64 word = s.structure.uint();
      if (s.structure.bad || (word >> 1) > 0xFFFFFFFFu) return false;
      u32 count = (u32)(word >> 1);
      json::Value content;
      if (word & 1) {
        if (top < 0 || !nested || !nested(ctx, (u32)top, depth + 1, &content)) return false;
      } else if (count) {
        if (count > s.structure.left()) return false;
        if (depth >= kBinaryMaxDepth) {
          // The loader does not read this deep: keep the count (it reports the loss), skip the rest.
          json::Value* items = arena_array<json::Value>(arena, count);
          for (u32 i = 0; i < count; i++) IW_NEW(items + i) json::Value();
          content.type = json::Type::Array;
          content.len = count;
          content.items = items;
          if (!skip(count)) return false;
        } else {
          u32 base = stack.len;
          for (u32 i = 0; i < count; i++) {
            json::Value child;
            if (!node(depth + 1, -1, &child)) return false;
            stack.push(child);
          }
          content = json::make_array(arena, Slice<const json::Value>(stack.data + base, count));
          stack.resize(base);
        }
      }
      if (content.is_array() && content.len) m[n++] = {"content", content};
    }
    if (set) m[n++] = {"marks", set_list[set - 1]};
    *out = object({m, n});
    return true;
  }

  // Reads the section's top nodes onto stack.
  bool read(u32 depth) {
    if (!dictionaries()) return false;
    for (u32 i = 0; i < sec->top; i++) {
      json::Value v;
      if (!node(depth, i, &v)) return false;
      stack.push(v);
    }
    sec->payload = payload.in;
    return sec->consumed();
  }
};

const char* const kBinaryDamaged = "Damaged inkwell binary data";
const char* const kBinaryUnknownCompressor = "Unknown inkwell binary compressor (register it in BinaryOptions::compressors)";

Decoded binary_error(const char* message) {
  Decoded d;
  d.error = message;
  return d;
}

Decoded binary_unframe_error(BinaryUnframe u) { return binary_error(u == BinaryUnframe::Unknown ? kBinaryUnknownCompressor : kBinaryDamaged); }

// The document from a single top node read straight into the schema, when it is one.
bool binary_fast_doc(const Schema* schema, NodeRef node, Decoded* out) {
  if (node->type != schema->top_node_type || node->marks) return false;
  out->doc = move(node);
  return true;
}

// ---------------------------------------------------------------------------------------------
// The binary codec

struct BinaryCodec final : Codec {
  const Schema* schema;
  BinaryCompressors compressors;

  BinaryCodec(const Schema* s, const BinaryOptions& o) : schema(s), compressors(o) {}

  Encoded encode(const Node* doc) override {
    BinaryTables tables;
    tables.start(schema);
    BinarySectionWriter section(schema, &tables);
    section.top(doc, false);
    BinaryWriter tables_out;
    tables.write(tables_out);
    BinaryWriter body;
    bool stored = compressors.writer.id == kStoredCompressorId;
    if (stored) {
      body.bytes(kBinaryMagic, 4);
      body.byte((u8)kBinaryVersion);
      body.byte(kStoredCompressorId);
    }
    body.buf.reserve((u32)(body.buf.len + tables_out.buf.len + section.size() + 20));
    body.column(tables_out);
    body.uint(section.size());
    section.finish(body);
    Encoded e;
    if (stored) {
      e.data = binary_to_string(move(body.buf));
      return e;
    }
    Array<u8> out;
    out.append(kBinaryMagic, 4);
    out.push((u8)kBinaryVersion);
    binary_frame(out, body.buf.slice(), compressors);
    e.data = binary_to_string(move(out));
    return e;
  }

  Decoded decode(Str data) override {
    if (!is_binary_doc(data)) return binary_error("Not an inkwell binary document");
    u8 version = (u8)data.ptr[4];
    if (version > kBinaryVersion) return binary_error("Unsupported inkwell binary version");
    if (version == 0) return binary_error(kBinaryDamaged);
    Array<u8> buf;
    Str body;
    BinaryUnframe u = binary_unframe(sub(data, 5), compressors, buf, &body);
    if (u != BinaryUnframe::Ok) return binary_unframe_error(u);
    BinaryReader r(body);
    Str tables_bytes, section_bytes;
    r.take(r.uint(), &tables_bytes);
    r.take(r.uint(), &section_bytes);
    BinaryTables tables;
    BinarySection section;
    if (!r.done() || !tables.read(tables_bytes) || !section.parse(section_bytes) || section.top != 1) return binary_error(kBinaryDamaged);
    if (tables.compatible(schema)) {
      BinarySection copy = section;
      BinaryFastReader fast(schema, &tables, &copy);
      Decoded d;
      if (fast.read(0)) {
        if (binary_fast_doc(schema, move(fast.stack[0]), &d)) return d;
      } else if (fast.status == BinaryStatus::Damaged) {
        return binary_error(kBinaryDamaged);
      }
    }
    Arena& arena = scratch();
    ArenaScope scope(arena);
    BinaryJsonReader slow(&tables, &section, arena);
    if (!slow.read(0)) return binary_error(kBinaryDamaged);
    Array<TypeVersion> saved;
    tables.versions(saved);
    return load_doc_json(schema, slow.stack[0], saved.slice(), true);
  }
};

Codec* format_create_binary(const Format* format, const FormatContext& context) {
  const BinaryOptions* o = (const BinaryOptions*)format->options;
  return heap_new<BinaryCodec>(context.schema, o ? *o : BinaryOptions{});
}

}  // namespace

bool is_binary_doc(Str data) { return data.len() >= 6 && memcmp(data.ptr, kBinaryMagic, 4) == 0; }

const Format kBinaryFormat = {.name = "binary", .create = format_create_binary};

const Compressor kStoredCompressor = {.id = kStoredCompressorId, .name = "stored"};
const Compressor kDeflateCompressor = {.id = kDeflateCompressorId, .name = "deflate", .compress = binary_deflate, .decompress = binary_inflate};

// ---------------------------------------------------------------------------------------------
// Chunked storage

namespace {

struct BinaryContainer;

struct BinaryNested {
  u32 local;  // index among the chunk's children
  BinaryContainer* container;
};

struct BinaryChunk {
  u32 id = 0;
  u32 count = 0;
  bool dirty = false;  // changed since it was written
  bool saved = false;  // its id is in the last committed (or loaded) index
  Array<BinaryNested> nested;  // increasing local order
};

struct BinaryContainer {
  NodeRef node;
  Array<BinaryChunk> chunks;
};

void binary_free_container(BinaryContainer* c, Array<u32>* ids) {
  for (BinaryChunk& ch : c->chunks) {
    if (ids) ids->push(ch.id);
    for (BinaryNested& n : ch.nested) binary_free_container(n.container, ids);
  }
  heap_delete(c);
}

void binary_collect_ids(const BinaryContainer* c, Array<u32>& out) {
  for (const BinaryChunk& ch : c->chunks) {
    out.push(ch.id);
    for (const BinaryNested& n : ch.nested) binary_collect_ids(n.container, out);
  }
}

// Old nested containers a re-packed span may reuse: by identity first, then in order by type.
struct BinaryPool {
  Array<BinaryContainer*> list;
  Array<u8> used;
  u32 cursor = 0;

  BinaryContainer* identity(const Node* node) {
    for (u32 i = 0; i < list.len; i++) {
      if (!used[i] && list[i]->node.get() == node) {
        used[i] = 1;
        return list[i];
      }
    }
    return nullptr;
  }
  BinaryContainer* same_type(const Node* node) {
    for (u32 i = cursor; i < list.len; i++) {
      if (!used[i] && list[i]->node->type == node->type) {
        used[i] = 1;
        cursor = i + 1;
        return list[i];
      }
    }
    return nullptr;
  }
};

}  // namespace

struct ChunkedState {
  const Schema* schema;
  ChunkedOptions options;
  BinaryCompressors compressors;
  u32 target;
  BinaryTables tables;
  BinaryContainer* root = nullptr;
  u32 next_id = 1;
  bool wrapped = false;  // next_id passed 2^32 - 1: fresh ids skip the ones in use
  Array<u32> pending_removed;  // chunks replaced since the last commit
  u64 serial = 0;              // of the latest update

  ChunkedState(const Schema* s, const ChunkedOptions& o) : schema(s), options(o), compressors(o.binary), target(max<u32>(o.target, 64)) {
    tables.start(s);
  }
  ~ChunkedState() { reset(); }

  void reset() {
    if (root) binary_free_container(root, nullptr);
    root = nullptr;
  }

  bool can_nest(const Node* n, u32 level) const {
    return level + 1 < kBinaryNestLevels && !n->is_text() && !n->is_leaf() && !n->inline_content() && !is_unknown(n) &&
           n->child_count() >= 2;
  }

  BinaryContainer* build(const Node* node, u32 level, Array<u32>& removed) {
    BinaryContainer* c = heap_new<BinaryContainer>();
    c->node = NodeRef(node);
    Array<const Node*> kids;
    node->content().collect(0, node->child_count(), kids);
    Array<u32> no_ids;
    c->chunks = pack(kids.slice(), nullptr, no_ids, removed, level);
    return c;
  }

  // Splits children into new (dirty) chunks, reusing the pool's nested containers. The chunks they
  // replace (ids) are removed; update gives the new chunks fresh ids when it writes them.
  Array<BinaryChunk> pack(Slice<const Node* const> children, BinaryPool* pool, Array<u32>& ids, Array<u32>& removed, u32 level) {
    u32 n = (u32)children.len;
    Array<BinaryContainer*> nest;
    nest.resize(n);
    for (u32 i = 0; i < n; i++) nest[i] = nullptr;
    if (pool)
      for (u32 i = 0; i < n; i++)
        if (can_nest(children[i], level)) nest[i] = pool->identity(children[i]);
    for (u32 i = 0; i < n; i++) {
      const Node* child = children[i];
      if (nest[i] || !can_nest(child, level) || child->size_ <= target) continue;
      BinaryContainer* match = pool ? pool->same_type(child) : nullptr;
      if (match) {
        update_container(match, child, removed, level + 1);
        nest[i] = match;
      } else if (child->size_ > 2 * target) {
        nest[i] = build(child, level + 1, removed);
      }
    }

    Array<u32> cuts;
    u64 total = 0;
    Array<u32> weights;
    weights.resize(n);
    for (u32 i = 0; i < n; i++) total += weights[i] = nest[i] ? 2 : children[i]->size_;
    if (total <= 2 * (u64)target) {
      cuts.push(n);
    } else {
      u64 acc = 0;
      for (u32 i = 0; i < n; i++) {
        acc += weights[i];
        if (acc >= target) {
          cuts.push(i + 1);
          acc = 0;
        }
      }
      if (acc > 0) {
        if (acc < target / 2 && cuts.len) cuts.last() = n;
        else cuts.push(n);
      }
    }

    Array<BinaryChunk> out;
    u32 start = 0;
    for (u32 cut : cuts) {
      BinaryChunk& ch = out.emplace();
      ch.count = cut - start;
      ch.dirty = true;
      for (u32 i = start; i < cut; i++)
        if (nest[i]) ch.nested.push({i - start, nest[i]});
      start = cut;
    }
    for (u32 id : ids) removed.push(id);
    if (pool)
      for (u32 i = 0; i < pool->list.len; i++)
        if (!pool->used[i]) binary_free_container(pool->list[i], &removed);
    return out;
  }

  u32 chunk_of(const Array<u32>& starts, u32 index) const {
    if (!starts.len) return 0;
    u32 lo = 0, hi = starts.len - 1;
    while (lo < hi) {
      u32 mid = (lo + hi + 1) / 2;
      if (starts[mid] <= index) lo = mid;
      else hi = mid - 1;
    }
    return lo;
  }

  BinaryContainer* nested_at(BinaryChunk& ch, u32 local) {
    for (BinaryNested& n : ch.nested)
      if (n.local == local) return n.container;
    return nullptr;
  }

  // When every changed child is a nested container of the same type, updates those in place.
  bool update_nested(Array<BinaryChunk>& chunks, const Array<u32>& starts, const Fragment& old, const Fragment& cur, u32 from, u32 to,
                     Array<u32>& removed, u32 level) {
    struct Todo {
      BinaryChunk* chunk;
      BinaryContainer* container;
      const Node* next;
    };
    Array<Todo> todo;
    for (u32 i = from; i < to; i++) {
      const Node* next = cur.child((i32)i);
      const Node* prev = old.child((i32)i);
      if (next == prev) continue;
      u32 k = chunk_of(starts, i);
      BinaryContainer* nc = nested_at(chunks[k], i - starts[k]);
      if (!nc || nc->node.get() != prev || prev->type != next->type || !can_nest(next, level) || next->size_ < target / 2) return false;
      todo.push({&chunks[k], nc, next});
    }
    for (Todo& t : todo) {
      // The parent chunk holds the nested node's markup and child count.
      if (!t.container->node->same_markup(t.next) || t.container->node->child_count() != t.next->child_count()) t.chunk->dirty = true;
      update_container(t.container, t.next, removed, level + 1);
    }
    return true;
  }

  void update_container(BinaryContainer* c, const Node* node, Array<u32>& removed, u32 level) {
    NodeRef prev = move(c->node);
    c->node = NodeRef(node);
    const Fragment& old = prev->content();
    const Fragment& cur = node->content();
    if (old.root == cur.root) return;
    u32 old_n = (u32)old.child_count();
    u32 new_n = (u32)cur.child_count();
    u32 a = (u32)old.shared_prefix(cur);
    u32 suffix = (u32)old.shared_suffix(cur, (i32)(min(old_n, new_n) - a));
    u32 b_old = old_n - suffix;
    u32 b_new = new_n - suffix;
    if (a == b_old && a == b_new) return;

    Array<BinaryChunk>& chunks = c->chunks;
    if (!chunks.len) {
      Array<const Node*> kids;
      cur.collect(0, (i32)new_n, kids);
      Array<u32> empty_ids;
      chunks = pack(kids.slice(), nullptr, empty_ids, removed, level);
      return;
    }
    Array<u32> starts;
    starts.resize(chunks.len);
    for (u32 i = 0, s = 0; i < chunks.len; i++) {
      starts[i] = s;
      s += chunks[i].count;
    }
    if (b_old == b_new && update_nested(chunks, starts, old, cur, a, b_old, removed, level)) return;

    u32 ci = chunk_of(starts, min(a, old_n ? old_n - 1 : 0));
    u32 cj = b_old > a ? chunk_of(starts, b_old - 1) : ci;
    // An insertion at a chunk boundary goes into the chunk before it, so appends grow the last chunk.
    if (a == b_old && ci > 0 && starts[ci] == a) cj = --ci;
    i64 delta = (i64)new_n - (i64)old_n;
    auto end = [&]() { return (u32)((i64)starts[cj] + chunks[cj].count + delta); };
    u64 weight = 0;
    for (u32 i = starts[ci], e = end(); i < e; i++) {
      const Node* child = cur.child((i32)i);
      weight += can_nest(child, level) && child->size_ > target ? 2 : child->size_;
    }
    if (weight < target / 2 && chunks.len > cj - ci + 1) {
      if (cj + 1 < chunks.len) cj++;
      else ci--;
    }
    BinaryPool pool;
    Array<u32> ids;
    for (u32 k = ci; k <= cj; k++) {
      ids.push(chunks[k].id);
      for (BinaryNested& nn : chunks[k].nested) {
        pool.list.push(nn.container);
        pool.used.push(0);
      }
    }
    Array<const Node*> kids;
    cur.collect((i32)starts[ci], (i32)end(), kids);
    Array<BinaryChunk> pieces = pack(kids.slice(), &pool, ids, removed, level);
    // The pool owns the old chunks' containers now: drop the chunks and put the pieces in place.
    chunks.remove_range(ci, cj + 1);
    for (u32 k = 0; k < pieces.len; k++) chunks.insert(ci + k, move(pieces[k]));
  }

  // Calls f(chunk, container, from_index, level) for every chunk in pre-order.
  template<typename F> void walk(BinaryContainer* c, u32 level, F& f) {
    u32 index = 0;
    for (BinaryChunk& ch : c->chunks) {
      f(ch, c, index, level);
      for (BinaryNested& n : ch.nested) walk(n.container, level + 1, f);
      index += ch.count;
    }
  }

  void encode_chunk(BinaryChunk& ch, BinaryContainer* c, u32 from, Array<u8>& out) {
    Array<const Node*> kids;
    c->node->content().collect((i32)from, (i32)(from + ch.count), kids);
    BinarySectionWriter w(schema, &tables);
    u32 next = 0;
    for (u32 i = 0; i < kids.len; i++) {
      bool nested = next < ch.nested.len && ch.nested[next].local == i;
      if (nested) next++;
      w.top(kids[i], nested);
    }
    BinaryWriter section;
    w.finish(section);
    binary_frame(out, section.buf.slice(), compressors);
  }

  void encode_tree(BinaryWriter& w, const BinaryContainer* c) {
    w.uint(c->chunks.len);
    for (const BinaryChunk& ch : c->chunks) {
      w.uint(ch.id);
      w.uint(ch.count);
      w.uint(ch.nested.len);
      for (const BinaryNested& n : ch.nested) {
        w.uint(n.local);
        encode_tree(w, n.container);
      }
    }
  }

  String encode_index() {
    BinarySectionWriter shell(schema, &tables);
    shell.top(root->node.get(), true);
    BinaryWriter shell_bytes;
    shell.finish(shell_bytes);
    BinaryWriter tree;
    tree.uint(next_id);
    encode_tree(tree, root);
    BinaryWriter tables_out;
    tables.write(tables_out);
    BinaryWriter body;
    body.column(tables_out);
    body.column(shell_bytes);
    body.column(tree);
    Array<u8> out;
    out.append(kChunkMagic, 4);
    out.push((u8)kChunkVersion);
    binary_frame(out, body.buf.slice(), compressors);
    return binary_to_string(move(out));
  }

  // An id no chunk of the layout, the last committed index or a save since uses. Past 2^32 - 1 the
  // ids start over at 1 and skip those (taken, filled on first use): the layout's and every chunk
  // replaced since the last commit, which an interrupted save may have stored and the committed
  // index may still need.
  u32 fresh_id(HashMap<u32, u8>& taken) {
    if (!wrapped) {
      u32 id = next_id++;
      if (next_id == 0) {
        wrapped = true;
        next_id = 1;
      }
      return id;
    }
    if (!taken.len) {
      Array<u32> ids;
      if (root) binary_collect_ids(root, ids);
      for (u32 id : ids) taken.set(id, 1);
      for (u32 id : pending_removed) taken.set(id, 1);
      taken.set(0, 1);
    }
    while (taken.contains(next_id)) next_id++;
    taken.set(next_id, 1);
    return next_id++;
  }

  ChunkUpdate update(const Node* doc) {
    ChunkUpdate u;
    u.serial = ++serial;
    if (!root) root = build(doc, 0, pending_removed);
    else update_container(root, doc, pending_removed, 0);
    // A changed chunk is never written over stored bytes: it gets a fresh id and the old one is
    // removed, so the last committed index (and any stored since) stays loadable. Until a commit,
    // the other chunks no committed index holds are written again, under their ids and with the
    // same bytes, so a save that failed or was interrupted is completed.
    HashMap<u32, u8> taken;
    auto write = [&](BinaryChunk& ch, BinaryContainer* c, u32 from, u32) {
      if (ch.saved && !ch.dirty) return;
      if (ch.dirty && ch.id) {
        pending_removed.push(ch.id);
        ch.id = 0;
      }
      if (!ch.id) ch.id = fresh_id(taken);
      ch.dirty = false;
      ch.saved = false;
      Array<u8> bytes;
      encode_chunk(ch, c, from, bytes);
      u.dirty.push({ch.id, binary_to_string(move(bytes))});
    };
    walk(root, 0, write);
    u.removed.append(pending_removed.data, pending_removed.len);
    u.index = encode_index();
    return u;
  }
  bool commit(const ChunkUpdate& u) {
    if (u.serial != serial || !root) return false;
    pending_removed.clear();
    auto mark = [](BinaryChunk& ch, BinaryContainer*, u32, u32) { ch.saved = true; };
    walk(root, 0, mark);
    return true;
  }
  // ---------------------------------------------------------------------------------------------
  // Loading

  bool parse_tree(BinaryReader& r, BinaryContainer* c, u32 level, HashMap<u32, u8>& seen, u32* max_id) {
    if (level >= kBinaryNestLevels) return false;
    u32 n = r.count(3);
    if (n == 0) return false;
    for (u32 i = 0; i < n && !r.bad; i++) {
      BinaryChunk& ch = c->chunks.emplace();
      ch.id = r.uint32();
      ch.count = r.uint32();
      u32 nn = r.count(2);
      if (r.bad || ch.id == 0 || seen.contains(ch.id)) return false;
      ch.saved = true;
      seen.set(ch.id, 1);
      if (ch.id > *max_id) *max_id = ch.id;
      for (u32 k = 0; k < nn; k++) {
        u32 local = r.uint32();
        if (r.bad || local >= ch.count || (ch.nested.len && local <= ch.nested.last().local)) return false;
        BinaryContainer* nc = heap_new<BinaryContainer>();
        ch.nested.push({local, nc});
        if (!parse_tree(r, nc, level + 1, seen, max_id)) return false;
      }
    }
    return !r.bad;
  }
};

namespace {

// Reads chunk sections through fetch, straight into nodes or as JSON.
struct BinaryChunkLoader {
  ChunkedState* state;
  const ChunkFetch* fetch;
  bool fast = true;
  BinaryStatus status = BinaryStatus::Ok;
  bool unknown_compressor = false;  // a chunk names a compressor this ChunkedDoc lacks
  Arena* arena = nullptr;
  Array<Array<u8>*> buffers;  // decompressed sections the JSON points into
  // The chunk being read at each nesting level (for the nested callbacks).
  struct Frame {
    BinaryChunk* chunk;
    u32 next;
  };
  Array<Frame> frames;

  ~BinaryChunkLoader() {
    for (Array<u8>* b : buffers) heap_delete(b);
  }

  bool section(u32 id, Array<u8>& buf, BinarySection* out) {
    Str bytes, body;
    if (!(*fetch)(id, &bytes)) return false;
    BinaryUnframe u = binary_unframe(bytes, state->compressors, buf, &body);
    if (u == BinaryUnframe::Unknown) unknown_compressor = true;
    return u == BinaryUnframe::Ok && out->parse(body);
  }

  const char* error() const { return unknown_compressor ? kBinaryUnknownCompressor : kBinaryDamaged; }

  BinaryContainer* nested_for(u32 local) {
    Frame& f = frames.last();
    if (f.next >= f.chunk->nested.len || f.chunk->nested[f.next].local != local) return nullptr;
    return f.chunk->nested[f.next++].container;
  }

  // Nodes of every chunk of c into kids.
  BinaryStatus nodes(BinaryContainer* c, u32 depth, Array<NodeRef>& kids) {
    for (BinaryChunk& ch : c->chunks) {
      Array<u8> buf;
      BinarySection sec;
      if (!section(ch.id, buf, &sec) || sec.top != ch.count) return BinaryStatus::Damaged;
      BinaryFastReader r(state->schema, &state->tables, &sec);
      r.nested = [](void* ctx, u32 local, u32 d, Fragment* out) { return ((BinaryChunkLoader*)ctx)->fragment(local, d, out); };
      r.ctx = this;
      frames.push({&ch, 0});
      bool ok = r.read(depth);
      bool all = frames.last().next == ch.nested.len;
      frames.pop();
      if (!ok) return r.status;
      if (!all) return BinaryStatus::Damaged;
      u32 local = 0;
      for (NodeRef& n : r.stack) {
        if (BinaryContainer* nc = nested_at(ch, local)) nc->node = n;
        kids.push(move(n));
        local++;
      }
    }
    return BinaryStatus::Ok;
  }

  static BinaryContainer* nested_at(BinaryChunk& ch, u32 local) {
    for (BinaryNested& n : ch.nested)
      if (n.local == local) return n.container;
    return nullptr;
  }

  BinaryStatus content(BinaryContainer* c, u32 depth, Fragment* out) {
    Array<NodeRef> kids;
    BinaryStatus s = nodes(c, depth, kids);
    if (s != BinaryStatus::Ok) return s;
    *out = Fragment::from_array(Slice<const Node* const>((const Node* const*)kids.data, kids.len));
    // Chunk counts are child counts: content that normalizes differently is not as stored.
    if ((u32)out->child_count() != kids.len) return BinaryStatus::Invalid;
    return BinaryStatus::Ok;
  }

  BinaryStatus fragment(u32 local, u32 depth, Fragment* out) {
    BinaryContainer* nc = nested_for(local);
    if (!nc) return BinaryStatus::Damaged;
    return content(nc, depth, out);
  }

  // JSON of every child of c.
  bool json_children(BinaryContainer* c, u32 depth, json::Value* out) {
    Array<json::Value> all;
    for (BinaryChunk& ch : c->chunks) {
      Array<u8>* buf = heap_new<Array<u8>>();
      buffers.push(buf);
      BinarySection sec;
      if (!section(ch.id, *buf, &sec) || sec.top != ch.count) return false;
      BinaryJsonReader r(&state->tables, &sec, *arena);
      r.nested = [](void* ctx, u32 local, u32 d, json::Value* v) { return ((BinaryChunkLoader*)ctx)->json_nested(local, d, v); };
      r.ctx = this;
      frames.push({&ch, 0});
      bool ok = r.read(depth);
      bool all_used = frames.last().next == ch.nested.len;
      frames.pop();
      if (!ok || !all_used) return false;
      for (const json::Value& v : r.stack) all.push(v);
    }
    *out = json::make_array(*arena, all.slice());
    return true;
  }

  bool json_nested(u32 local, u32 depth, json::Value* out) {
    BinaryContainer* nc = nested_for(local);
    return nc && json_children(nc, depth, out);
  }
};

}  // namespace

ChunkedDoc::ChunkedDoc(const Schema* schema, const ChunkedOptions& options) : state(heap_new<ChunkedState>(schema, options)) {}

ChunkedDoc::~ChunkedDoc() { heap_delete(state); }

ChunkUpdate ChunkedDoc::update(const Node* doc) { return state->update(doc); }

bool ChunkedDoc::commit(const ChunkUpdate& u) { return state->commit(u); }

const Node* ChunkedDoc::doc() const { return state->root ? state->root->node.get() : nullptr; }

u32 ChunkedDoc::chunk_count() const {
  if (!state->root) return 0;
  Array<u32> ids;
  binary_collect_ids(state->root, ids);
  return ids.len;
}

u32 ChunkedDoc::locate(i32 pos) const {
  const BinaryContainer* c = state->root;
  if (!c || pos < 0) return 0;
  i32 base = 0;
  for (;;) {
    const Fragment& content = c->node->content();
    u32 index = 0;
    i32 start = base;
    const BinaryChunk* found = nullptr;
    for (const BinaryChunk& ch : c->chunks) {
      i32 size = content.offset_at((i32)(index + ch.count)) - content.offset_at((i32)index);
      if (pos < start + size) {
        found = &ch;
        break;
      }
      start += size;
      index += ch.count;
    }
    if (!found) return 0;
    const BinaryContainer* inner = nullptr;
    for (const BinaryNested& n : found->nested) {
      i32 at = base + content.offset_at((i32)(index + n.local));
      if (pos > at && pos < at + n.container->node->node_size() - 1) {
        inner = n.container;
        base = at + 1;
        break;
      }
    }
    if (!inner) return found->id;
    c = inner;
  }
}

Decoded ChunkedDoc::load(Str index, const ChunkFetch& fetch) {
  ChunkedState& s = *state;
  s.reset();
  s.pending_removed.clear();
  s.serial++;  // updates before the load can no longer commit
  s.next_id = 1;
  s.wrapped = false;
  s.tables.start(s.schema);
  if (index.len() < 5 || memcmp(index.ptr, kChunkMagic, 4) != 0) return binary_error("Not an inkwell chunk index");
  u8 version = (u8)index.ptr[4];
  if (version > kChunkVersion) return binary_error("Unsupported inkwell chunk version");
  Array<u8> buf;
  Str body;
  if (version == 0) return binary_error(kBinaryDamaged);
  BinaryUnframe u = binary_unframe(sub(index, 5), s.compressors, buf, &body);
  if (u != BinaryUnframe::Ok) return binary_unframe_error(u);
  BinaryReader r(body);
  Str tables_bytes, shell_bytes, tree_bytes;
  r.take(r.uint(), &tables_bytes);
  r.take(r.uint(), &shell_bytes);
  r.take(r.uint(), &tree_bytes);
  BinaryContainer* root = heap_new<BinaryContainer>();
  HashMap<u32, u8> seen;
  u32 max_id = 0;
  BinaryReader tree(tree_bytes);
  u32 next_id = tree.uint32();
  BinarySection shell;
  if (!r.done() || !s.tables.read(tables_bytes) || !s.parse_tree(tree, root, 0, seen, &max_id) || !tree.done() || !shell.parse(shell_bytes) ||
      shell.top != 1) {
    binary_free_container(root, nullptr);
    s.tables.start(s.schema);
    return binary_error(kBinaryDamaged);
  }
  // Ids past the largest stored one, unless the stored ones reach 2^32 - 1 (then they wrapped).
  s.wrapped = max_id == 0xFFFFFFFFu;
  s.next_id = s.wrapped ? max<u32>(next_id, 1) : max(next_id, max_id + 1);

  // The shell's one node is nested: its children are the root container's.
  BinaryChunk shell_chunk;
  shell_chunk.count = 1;
  shell_chunk.nested.push({0, root});
  BinaryChunkLoader loader{&s, &fetch};
  if (s.tables.compatible(s.schema)) {
    BinarySection copy = shell;
    BinaryFastReader fast(s.schema, &s.tables, &copy);
    fast.nested = [](void* ctx, u32 local, u32 d, Fragment* out) { return ((BinaryChunkLoader*)ctx)->fragment(local, d, out); };
    fast.ctx = &loader;
    loader.frames.push({&shell_chunk, 0});
    bool ok = fast.read(0) && loader.frames.last().next == 1;
    loader.frames.clear();
    Decoded d;
    if (ok && binary_fast_doc(s.schema, NodeRef(fast.stack[0].get()), &d)) {
      root->node = d.doc;
      s.root = root;
      // Entries keep their indices: later chunks extend these tables.
      Array<TypeVersion> current;
      type_versions(s.schema, current);
      for (const TypeVersion& v : current) s.tables.set_version(v.name, v.version);
      return d;
    }
    if (!ok && fast.status == BinaryStatus::Damaged) {
      binary_free_container(root, nullptr);
      s.tables.start(s.schema);
      return binary_error(loader.error());
    }
  }
  Arena& arena = scratch();
  ArenaScope scope(arena);
  loader.arena = &arena;
  BinaryJsonReader slow(&s.tables, &shell, arena);
  slow.nested = [](void* ctx, u32 local, u32 d, json::Value* v) { return ((BinaryChunkLoader*)ctx)->json_nested(local, d, v); };
  slow.ctx = &loader;
  loader.frames.push({&shell_chunk, 0});
  bool ok = slow.read(0) && loader.frames.last().next == 1;
  loader.frames.clear();
  Decoded d;
  if (ok) {
    Array<TypeVersion> saved;
    s.tables.versions(saved);
    d = load_doc_json(s.schema, slow.stack[0], saved.slice(), true);
    // Everything is rewritten (with fresh tables) on the next update.
    binary_collect_ids(root, s.pending_removed);
  } else {
    d = binary_error(loader.error());
  }
  binary_free_container(root, nullptr);
  s.tables.start(s.schema);
  return d;
}

}  // namespace iw::format
