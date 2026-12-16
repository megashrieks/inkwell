// JSON parser and writer (see json.h).
#include "format/json.h"

#include <locale.h>
#include <stdio.h>
#include <stdlib.h>

namespace iw::json {

const Value kNull;

const Value& Value::operator[](usize i) const {
  if (type != Type::Array || i >= len) return kNull;
  return items[i];
}

const Value& Value::find(Str key) const {
  if (type != Type::Object) return kNull;
  for (u32 i = 0; i < len; i++)
    if (members[i].key == key) return members[i].value;
  return kNull;
}

bool Value::has(Str key) const {
  if (type != Type::Object) return false;
  for (u32 i = 0; i < len; i++)
    if (members[i].key == key) return true;
  return false;
}

// ------------------------------------------------------------------------------------------
// Shared helpers

namespace {

// SWAR byte tests over 8 bytes at a time (little and big endian alike: only "any byte" matters).
constexpr u64 kOnes = 0x0101010101010101ull;
constexpr u64 kHighs = 0x8080808080808080ull;
IW_INLINE u64 has_zero(u64 v) { return (v - kOnes) & ~v & kHighs; }
IW_INLINE u64 has_byte(u64 v, u8 b) { return has_zero(v ^ (kOnes * b)); }
IW_INLINE u64 has_less(u64 v, u8 n) { return (v - kOnes * n) & ~v & kHighs; }
// Any byte that is '"', '\\', a control character or non-ASCII.
IW_INLINE bool special8(const u8* p) {
  u64 v;
  memcpy(&v, p, 8);
  return (has_byte(v, '"') | has_byte(v, '\\') | has_less(v, 0x20) | (v & kHighs)) != 0;
}

// Length of the valid UTF-8 sequence at p (lead byte >= 0x80), or 0 when invalid or truncated.
IW_INLINE u32 utf8_valid_len(const u8* p, const u8* end) {
  u8 c = p[0];
  usize avail = (usize)(end - p);
  if (c >= 0xC2 && c <= 0xDF) return avail >= 2 && (p[1] & 0xC0) == 0x80 ? 2 : 0;
  if (c >= 0xE0 && c <= 0xEF) {
    if (avail < 3 || (p[2] & 0xC0) != 0x80) return 0;
    u8 lo = c == 0xE0 ? 0xA0 : 0x80, hi = c == 0xED ? 0x9F : 0xBF;  // overlong / surrogates
    return p[1] >= lo && p[1] <= hi ? 3 : 0;
  }
  if (c >= 0xF0 && c <= 0xF4) {
    if (avail < 4 || (p[2] & 0xC0) != 0x80 || (p[3] & 0xC0) != 0x80) return 0;
    u8 lo = c == 0xF0 ? 0x90 : 0x80, hi = c == 0xF4 ? 0x8F : 0xBF;  // overlong / above U+10FFFF
    return p[1] >= lo && p[1] <= hi ? 4 : 0;
  }
  return 0;
}

constexpr f64 kPow10[] = {1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,  1e10, 1e11,
                          1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};

// strtod on a JSON number token, independent of the C locale's decimal point.
f64 strtod_c(const char* s, usize n) {
  char stack[128];
  char* buf = stack;
  ArenaScope scope(scratch());
  if (n + 1 > sizeof stack) buf = arena_array<char>(scratch(), n + 1);
  memcpy(buf, s, n);
  buf[n] = 0;
  const lconv* lc = localeconv();
  char point = lc && lc->decimal_point && lc->decimal_point[0] ? lc->decimal_point[0] : '.';
  if (point != '.')
    for (usize i = 0; i < n; i++)
      if (buf[i] == '.') buf[i] = point;
  return strtod(buf, nullptr);
}

}  // namespace

// ------------------------------------------------------------------------------------------
// Parser

namespace {

struct Frame {
  u32 temp_start;  // first entry of this container in Parser::temp
  bool object;
  Str key;  // objects: key of the member being parsed
};

struct Parser {
  const u8* begin;
  const u8* p;
  const u8* end;
  Arena* arena;
  const ParseOptions* opt;
  Array<Member> temp;  // entries of the open containers, innermost last
  Array<Frame> frames;
  const char* error = nullptr;
  const u8* error_at = nullptr;

  bool fail(const char* msg, const u8* at) {
    if (!error) {
      error = msg;
      error_at = at;
    }
    return false;
  }

  IW_INLINE void skip_ws() {
    while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++;
  }

  bool parse_literal(const char* word, usize n) {
    if ((usize)(end - p) < n || memcmp(p, word, n) != 0) return fail("invalid literal", p);
    p += n;
    return true;
  }

  bool parse_number(Value* v) {
    const u8* start = p;
    bool neg = false;
    if (*p == '-') {
      neg = true;
      p++;
    }
    if (p >= end || (u8)(*p - '0') > 9) return fail("invalid number", p);
    u64 mant = 0;
    i32 digits = 0;    // significant digits accumulated in mant
    i32 dropped = 0;   // integer digits beyond the 19 that fit (each scales by 10)
    bool exact = true; // every digit fit in mant
    if (*p == '0') {
      p++;
      if (p < end && (u8)(*p - '0') <= 9) return fail("leading zeros are not allowed", p);
    } else {
      while (p < end && (u8)(*p - '0') <= 9) {
        if (digits < 19) {
          mant = mant * 10 + (u64)(*p - '0');
          digits++;
        } else {
          dropped++;
          if (*p != '0') exact = false;
        }
        p++;
      }
    }
    i32 frac = 0;  // fraction digits accumulated in mant
    if (p < end && *p == '.') {
      p++;
      if (p >= end || (u8)(*p - '0') > 9) return fail("expected a digit after the decimal point", p);
      while (p < end && (u8)(*p - '0') <= 9) {
        if (digits < 19) {
          if (mant || *p != '0') digits++;
          mant = mant * 10 + (u64)(*p - '0');
          frac++;
        } else if (*p != '0') {
          exact = false;
        }
        p++;
      }
    }
    i64 exp = 0;
    if (p < end && (*p == 'e' || *p == 'E')) {
      p++;
      bool eneg = false;
      if (p < end && (*p == '+' || *p == '-')) eneg = *p++ == '-';
      if (p >= end || (u8)(*p - '0') > 9) return fail("expected a digit in the exponent", p);
      while (p < end && (u8)(*p - '0') <= 9) {
        if (exp < 100000000) exp = exp * 10 + (*p - '0');
        p++;
      }
      if (eneg) exp = -exp;
    }
    v->type = Type::Number;
    i64 e = exp + dropped - frac;
    if (mant == 0 && exact) {
      v->num = neg ? -0.0 : 0.0;
      return true;
    }
    // Clinger's fast path: an exact integer times or divided by an exact power of ten rounds once.
    if (exact && mant <= (1ull << 53)) {
      f64 m = (f64)mant;
      if (e >= -22 && e <= 22) {
        v->num = e < 0 ? m / kPow10[-e] : m * kPow10[e];
        if (neg) v->num = -v->num;
        return true;
      }
      if (e > 22 && e <= 22 + 15) {
        f64 scaled = m * kPow10[e - 22];  // exact while below 2^53
        if (scaled <= 9007199254740992.0) {
          v->num = scaled * 1e22;
          if (neg) v->num = -v->num;
          return true;
        }
      }
    }
    v->num = strtod_c((const char*)start, (usize)(p - start));
    // Overflow would make the value infinite, which JSON cannot represent (the writer emits null),
    // so it is an error rather than a silent change. Underflow to zero or a subnormal is kept, as
    // in JavaScript.
    if (!(v->num - v->num == 0)) return fail("number out of range", start);
    return true;
  }

  static IW_INLINE i32 hex(u8 c) {
    if ((u8)(c - '0') <= 9) return c - '0';
    c |= 0x20;
    if ((u8)(c - 'a') <= 5) return c - 'a' + 10;
    return -1;
  }

  // Four hex digits at q (bounded by limit). Returns false without recording an error.
  static bool hex4(const u8* q, const u8* limit, u32* out) {
    if (limit - q < 4) return false;
    u32 v = 0;
    for (i32 i = 0; i < 4; i++) {
      i32 h = hex(q[i]);
      if (h < 0) return false;
      v = v << 4 | (u32)h;
    }
    *out = v;
    return true;
  }

  // p is at the opening quote. Leaves p after the closing quote.
  bool parse_string(Str* out) {
    const u8* start = ++p;
    for (;;) {
      while (end - p >= 8 && !special8(p)) p += 8;
      if (p >= end) return fail("unterminated string", start - 1);
      u8 c = *p;
      if (c == '"') break;
      if (c == '\\') return parse_escaped(start, out);
      if (c < 0x20) return fail("control character in string", p);
      if (c >= 0x80) {
        u32 n = utf8_valid_len(p, end);
        if (!n) {
          if (opt->replace_invalid) return parse_escaped(start, out);
          return fail("invalid UTF-8 in string", p);
        }
        p += n;
        continue;
      }
      p++;
    }
    usize n = (usize)(p - start);
    p++;
    if (n > 0xFFFFFFFFu) return fail("string too long", start);
    if (opt->copy_strings && n) {
      char* s = arena_array<char>(*arena, n);
      memcpy(s, start, n);
      *out = Str(s, n);
    } else {
      *out = Str((const char*)start, n);
    }
    return true;
  }

  // Slow path: the string has escapes (or invalid UTF-8 to replace). Decodes from start.
  bool parse_escaped(const u8* start, Str* out) {
    // Find the closing quote first, to size the output.
    const u8* q = p;
    while (q < end && *q != '"') {
      if (*q == '\\') {
        if (end - q < 2) return fail("unterminated string", start - 1);
        q += 2;
      } else {
        q++;
      }
    }
    if (q >= end) return fail("unterminated string", start - 1);
    usize raw = (usize)(q - start);
    if (raw > 0xFFFFFFFFu / 3) return fail("string too long", start);
    // Escapes only shrink the text; replacement characters can triple an invalid byte.
    char* buf = arena_array<char>(*arena, opt->replace_invalid ? raw * 3 : raw);
    char* w = buf;
    p = start;
    while (p < q) {
      u8 c = *p;
      if (c == '\\') {
        u8 e = p[1];  // the scan above guarantees the escaped byte is before q
        p += 2;
        switch (e) {
          case '"': *w++ = '"'; break;
          case '\\': *w++ = '\\'; break;
          case '/': *w++ = '/'; break;
          case 'b': *w++ = '\b'; break;
          case 'f': *w++ = '\f'; break;
          case 'n': *w++ = '\n'; break;
          case 'r': *w++ = '\r'; break;
          case 't': *w++ = '\t'; break;
          case 'u': {
            u32 cu;
            const u8* at = p - 2;
            if (!hex4(p, q, &cu)) return fail("invalid \\u escape", at);
            p += 4;
            u32 cp = cu;
            if (cu >= 0xD800 && cu <= 0xDBFF) {
              u32 lo;
              if (q - p >= 6 && p[0] == '\\' && p[1] == 'u' && hex4(p + 2, q, &lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
                cp = 0x10000 + ((cu - 0xD800) << 10) + (lo - 0xDC00);
                p += 6;
              } else {
                if (!opt->replace_invalid) return fail("unpaired surrogate in \\u escape", at);
                cp = 0xFFFD;
              }
            } else if (cu >= 0xDC00 && cu <= 0xDFFF) {
              if (!opt->replace_invalid) return fail("unpaired surrogate in \\u escape", at);
              cp = 0xFFFD;
            }
            w += utf8_encode(cp, w);
            break;
          }
          default: return fail("invalid escape", p - 2);
        }
        continue;
      }
      if (c < 0x20) return fail("control character in string", p);
      if (c >= 0x80) {
        u32 n = utf8_valid_len(p, q);
        if (!n) {
          if (!opt->replace_invalid) return fail("invalid UTF-8 in string", p);
          w += utf8_encode(0xFFFD, w);
          p++;
          continue;
        }
        memcpy(w, p, n);
        w += n;
        p += n;
        continue;
      }
      *w++ = (char)c;
      p++;
    }
    p = q + 1;
    *out = Str(buf, (usize)(w - buf));
    return true;
  }

  bool parse_key(Frame& f) {
    if (p >= end || *p != '"') return fail("expected a string key", p);
    if (!parse_string(&f.key)) return false;
    skip_ws();
    if (p >= end || *p != ':') return fail("expected ':' after the key", p);
    p++;
    skip_ws();
    return true;
  }

  Value close(const Frame& f) {
    Value v;
    u32 n = temp.len - f.temp_start;
    v.len = n;
    if (f.object) {
      v.type = Type::Object;
      Member* m = n ? arena_array<Member>(*arena, n) : nullptr;
      if (n) memcpy((void*)m, (const void*)(temp.data + f.temp_start), n * sizeof(Member));
      v.members = m;
    } else {
      v.type = Type::Array;
      Value* items = n ? arena_array<Value>(*arena, n) : nullptr;
      for (u32 i = 0; i < n; i++) items[i] = temp[f.temp_start + i].value;
      v.items = items;
    }
    temp.len = f.temp_start;
    return v;
  }

  bool run(Value* out) {
    if (end - p >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF) p += 3;
    skip_ws();
    for (;;) {
      if (p >= end) return fail("unexpected end of input", p);
      Value v;
      u8 c = *p;
      if (c == '{' || c == '[') {
        if (frames.len >= opt->max_depth) return fail("nesting too deep", p);
        bool object = c == '{';
        p++;
        skip_ws();
        if (p < end && *p == (object ? '}' : ']')) {
          p++;
          v.type = object ? Type::Object : Type::Array;
        } else {
          Frame& f = frames.push({temp.len, object, Str()});
          if (object && !parse_key(f)) return false;
          continue;
        }
      } else if (c == '"') {
        Str s;
        if (!parse_string(&s)) return false;
        v.type = Type::String;
        v.str = s.ptr;
        v.len = (u32)s.len();
      } else if (c == 't') {
        if (!parse_literal("true", 4)) return false;
        v.type = Type::Bool;
        v.boolean = true;
      } else if (c == 'f') {
        if (!parse_literal("false", 5)) return false;
        v.type = Type::Bool;
      } else if (c == 'n') {
        if (!parse_literal("null", 4)) return false;
      } else if (c == '-' || (u8)(c - '0') <= 9) {
        if (!parse_number(&v)) return false;
      } else {
        return fail("unexpected character", p);
      }
      // Attach v to its container; closing containers attach in turn.
      for (;;) {
        if (frames.empty()) {
          skip_ws();
          if (p != end) return fail("unexpected text after the value", p);
          *out = v;
          return true;
        }
        Frame& f = frames.last();
        temp.push({f.key, v});
        skip_ws();
        if (p >= end) return fail("unexpected end of input", p);
        if (*p == ',') {
          p++;
          skip_ws();
          if (f.object && !parse_key(f)) return false;
          break;
        }
        if (*p != (f.object ? '}' : ']')) return fail(f.object ? "expected ',' or '}'" : "expected ',' or ']'", p);
        p++;
        v = close(f);
        frames.pop();
      }
    }
  }
};

}  // namespace

bool parse(Str text, Arena& arena, Value* out, Error* err, const ParseOptions& options) {
  *out = Value();
  Parser ps{(const u8*)text.ptr, (const u8*)text.ptr, (const u8*)text.ptr + text.len(), &arena, &options};
  if (ps.run(out)) return true;
  *out = Value();
  if (err) {
    usize offset = ps.error_at ? (usize)(ps.error_at - ps.begin) : 0;
    offset = min(offset, text.len());
    u32 line = 1, col = 1;
    for (usize i = 0; i < offset; i++) {
      if (text.ptr[i] == '\n') {
        line++;
        col = 1;
      } else {
        col++;
      }
    }
    *err = {offset, line, col, ps.error};
  }
  return false;
}

// ------------------------------------------------------------------------------------------
// Builders and equality

Value make_bool(bool b) {
  Value v;
  v.type = Type::Bool;
  v.boolean = b;
  return v;
}

Value make_number(f64 n) {
  Value v;
  v.type = Type::Number;
  v.num = n;
  return v;
}

Value make_string(Arena& a, Str s) {
  Value v;
  v.type = Type::String;
  char* p = arena_array<char>(a, s.len() ? s.len() : 1);
  if (s.len()) memcpy(p, s.ptr, s.len());
  v.str = p;
  v.len = (u32)s.len();
  return v;
}

Value make_array(Arena& a, Slice<const Value> items) {
  Value v;
  v.type = Type::Array;
  Value* p = items.len ? arena_array<Value>(a, items.len) : nullptr;
  for (usize i = 0; i < items.len; i++) p[i] = items[i];
  v.items = p;
  v.len = (u32)items.len;
  return v;
}

Value make_object(Arena& a, Slice<const Member> members) {
  Value v;
  v.type = Type::Object;
  Member* p = members.len ? arena_array<Member>(a, members.len) : nullptr;
  for (usize i = 0; i < members.len; i++) {
    char* k = arena_array<char>(a, members[i].key.len() ? members[i].key.len() : 1);
    if (members[i].key.len()) memcpy(k, members[i].key.ptr, members[i].key.len());
    p[i].key = Str(k, members[i].key.len());
    p[i].value = members[i].value;
  }
  v.members = p;
  v.len = (u32)members.len;
  return v;
}

bool equal(const Value& a, const Value& b) {
  struct Pair {
    const Value* a;
    const Value* b;
  };
  Array<Pair> work;
  work.push({&a, &b});
  while (!work.empty()) {
    Pair pr = work.last();
    work.pop();
    const Value& x = *pr.a;
    const Value& y = *pr.b;
    if (x.type != y.type) return false;
    switch (x.type) {
      case Type::Null: break;
      case Type::Bool:
        if (x.boolean != y.boolean) return false;
        break;
      case Type::Number:
        if (!(x.num == y.num)) return false;
        break;
      case Type::String:
        if (x.string() != y.string()) return false;
        break;
      case Type::Array:
        if (x.len != y.len) return false;
        for (u32 i = 0; i < x.len; i++) work.push({&x.items[i], &y.items[i]});
        break;
      case Type::Object:
        if (x.len != y.len) return false;
        for (u32 i = 0; i < x.len; i++) {
          if (x.members[i].key != y.members[i].key) return false;
          work.push({&x.members[i].value, &y.members[i].value});
        }
        break;
    }
  }
  return true;
}

// ------------------------------------------------------------------------------------------
// Writer

// Inline appends straight into the String's buffer (keeping its terminating zero): the writer
// makes many tiny appends, and a call per punctuation byte dominated serialization time.
static IW_INLINE char* put_space(String& out, usize n) {
  Array<char>& b = out.buf;
  u32 len = b.len ? b.len - 1 : 0;
  u32 need = len + (u32)n + 1;
  if (IW_UNLIKELY(need > b.cap)) b.grow_for(need);
  b.len = need;
  b.data[need - 1] = 0;
  return b.data + len;
}
static IW_INLINE void put(String& out, const char* p, usize n) { memcpy(put_space(out, n), p, n); }
static IW_INLINE void put(String& out, Str s) { put(out, s.ptr, s.len()); }
static IW_INLINE void put(String& out, char c) { *put_space(out, 1) = c; }

static void append_u64(String& out, u64 v) {
  char buf[24];
  char* e = buf + sizeof buf;
  char* s = e;
  do {
    *--s = (char)('0' + v % 10);
    v /= 10;
  } while (v);
  put(out, s, (usize)(e - s));
}

void write_number(String& out, f64 v) {
  if (!(v == v) || v - v != 0) {  // NaN or infinite
    put(out, "null", 4);
    return;
  }
  if (v == 0) {
    put(out, signbit(v) ? Str("-0") : Str("0"));
    return;
  }
  f64 a = fabs(v);
  if (a < 9007199254740992.0 && floor(a) == a) {
    if (v < 0) put(out, '-');
    append_u64(out, (u64)a);
    return;
  }
  char buf[40];
  i32 n = 0;
  if (a < 2.2250738585072014e-308) {
    // Subnormals carry fewer digits than 15: find the shortest precision that round trips
    // (round tripping is monotonic in the precision).
    i32 lo = 1, hi = 17;
    while (lo < hi) {
      i32 mid = (lo + hi) / 2;
      n = snprintf(buf, sizeof buf, "%.*g", mid, v);
      if (strtod_c(buf, (usize)n) == v) hi = mid;
      else lo = mid + 1;
    }
    n = snprintf(buf, sizeof buf, "%.*g", lo, v);
  } else {
    // Any decimal of up to 15 digits survives a round trip through a normal double, so %.15g
    // finds the shortest form whenever one that short exists.
    for (i32 prec = 15; prec <= 17; prec++) {
      n = snprintf(buf, sizeof buf, "%.*g", prec, v);
      if (prec == 17 || strtod_c(buf, (usize)n) == v) break;
    }
  }
  const lconv* lc = localeconv();
  char point = lc && lc->decimal_point && lc->decimal_point[0] ? lc->decimal_point[0] : '.';
  if (point != '.')
    for (i32 i = 0; i < n; i++)
      if (buf[i] == point) buf[i] = '.';
  put(out, buf, (usize)n);
}

static void append_u_escape(String& out, u32 cu) {
  static const char kHex[] = "0123456789abcdef";
  char e[6] = {'\\', 'u', kHex[(cu >> 12) & 15], kHex[(cu >> 8) & 15], kHex[(cu >> 4) & 15], kHex[cu & 15]};
  put(out, e, 6);
}

void write_string(String& out, Str s, bool ascii_only) {
  out.buf.reserve((u32)min<usize>((usize)out.buf.len + s.len() + 3, 0xFFFFFFF0u));
  put(out, '"');
  const u8* p = (const u8*)s.ptr;
  const u8* end = p + s.len();
  const u8* run = p;
  for (;;) {
    while (end - p >= 8 && !special8(p)) p += 8;
    while (p < end && *p >= 0x20 && *p < 0x80 && *p != '"' && *p != '\\') p++;
    if (p > run) put(out, (const char*)run, (usize)(p - run));
    if (p >= end) break;
    u8 c = *p;
    if (c < 0x80) {
      switch (c) {
        case '"': put(out, "\\\"", 2); break;
        case '\\': put(out, "\\\\", 2); break;
        case '\n': put(out, "\\n", 2); break;
        case '\r': put(out, "\\r", 2); break;
        case '\t': put(out, "\\t", 2); break;
        case '\b': put(out, "\\b", 2); break;
        case '\f': put(out, "\\f", 2); break;
        default: append_u_escape(out, c); break;
      }
      p++;
    } else {
      u32 n = utf8_valid_len(p, end);
      if (!n) {
        if (ascii_only) append_u_escape(out, 0xFFFD);
        else put(out, "\xEF\xBF\xBD", 3);
        p++;
      } else if (ascii_only) {
        u32 cp;
        utf8_decode((const char*)p, n, &cp);
        if (cp >= 0x10000) {
          cp -= 0x10000;
          append_u_escape(out, 0xD800 + (cp >> 10));
          append_u_escape(out, 0xDC00 + (cp & 0x3FF));
        } else {
          append_u_escape(out, cp);
        }
        p += n;
      } else {
        put(out, (const char*)p, n);
        p += n;
      }
    }
    run = p;
  }
  put(out, '"');
}

void Writer::newline(u32 depth) {
  put(*out, '\n');
  for (u32 i = 0, n = depth * options.indent; i < n; i++) put(*out, ' ');
}

void Writer::before_value() {
  if (stack.empty()) return;
  u8& top = stack.last();
  if (top & 1) {
    IW_ASSERT(after_key);  // object members need a key first
    after_key = false;
    return;
  }
  if (top & 2) put(*out, ',');
  top |= 2;
  if (options.indent) newline(stack.len);
}

void Writer::close(u8 kind, char c) {
  IW_ASSERT(!stack.empty() && (stack.last() & 1) == kind && !after_key);
  bool any = (stack.last() & 2) != 0;
  stack.pop();
  if (any && options.indent) newline(stack.len);
  put(*out, c);
}

void Writer::begin_object() {
  before_value();
  put(*out, '{');
  stack.push(1);
}

void Writer::end_object() { close(1, '}'); }

void Writer::begin_array() {
  before_value();
  put(*out, '[');
  stack.push(0);
}

void Writer::end_array() { close(0, ']'); }

void Writer::key(Str k) {
  IW_ASSERT(!stack.empty() && (stack.last() & 1) && !after_key);
  u8& top = stack.last();
  if (top & 2) put(*out, ',');
  top |= 2;
  if (options.indent) newline(stack.len);
  write_string(*out, k, options.ascii_only);
  if (options.indent) put(*out, ": ", 2);
  else put(*out, ':');
  after_key = true;
}

void Writer::null() {
  before_value();
  put(*out, "null", 4);
}

void Writer::boolean(bool b) {
  before_value();
  put(*out, b ? Str("true") : Str("false"));
}

void Writer::number(f64 n) {
  before_value();
  write_number(*out, n);
}

void Writer::string(Str s) {
  before_value();
  write_string(*out, s, options.ascii_only);
}

void Writer::raw(Str json_text) {
  before_value();
  put(*out, json_text);
}
void Writer::value(const Value& root) {
  // Iterative, so DOM depth never costs stack.
  struct Item {
    const Value* v;
    u32 next;  // next child to write
  };
  Array<Item> work;
  work.push({&root, 0});
  while (!work.empty()) {
    Item& it = work.last();
    const Value& v = *it.v;
    if (it.next == 0) {
      switch (v.type) {
        case Type::Null: null(); break;
        case Type::Bool: boolean(v.boolean); break;
        case Type::Number: number(v.num); break;
        case Type::String: string(v.string()); break;
        case Type::Array: begin_array(); break;
        case Type::Object: begin_object(); break;
      }
      if (v.type != Type::Array && v.type != Type::Object) {
        work.pop();
        continue;
      }
    }
    if (it.next == v.len) {
      if (v.type == Type::Array) end_array();
      else end_object();
      work.pop();
      continue;
    }
    u32 i = it.next++;
    if (v.type == Type::Object) {
      key(v.members[i].key);
      work.push({&v.members[i].value, 0});
    } else {
      work.push({&v.items[i], 0});
    }
  }
}

void write(String& out, const Value& v, const WriteOptions& options) {
  Writer w{&out, options};
  w.value(v);
}

}  // namespace iw::json
