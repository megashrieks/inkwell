// Utility class compiler (see classes.h). Sections: storage and interning, CSS value
// parsing (lengths, calc(), colors, shadows, grid tracks), the class token parser, utilities,
// variants and selectors, class merge, ordering, and the class string cache.
#include "ui/classes.h"
#include "ui/diagnostics_internal.h"
#include "ui/motion_presets.h"

namespace iw::ui {

namespace classes_impl {

// ---------------------------------------------------------------------------------------------
// Storage. A class string compiles into its own ClassMemory (freed with the set); what all sets
// share (custom property names, interned track lists, the static utility table) lives in one arena
// for the life of the process. Decls, conds and strings are copied out of scratch space when a class
// string compiles.

Arena g_cls_arena;
ClassMemory* g_target = nullptr;  // classes_memory_target

struct ChunkHead {
  ChunkHead* next;
  usize size;
};

// Chunks double up to 64 KB (the first one: m.cap when set before any allocation, else 1 KB).
void* chunk_alloc(ClassMemory& m, usize size, usize align) {
  usize at = align_up(m.used, align);
  if (!m.chunks || at + size > m.cap) {
    usize cap = !m.cap ? 1024 : m.chunks ? min<usize>(m.cap * 2, 64 * 1024) : m.cap;
    usize want = sizeof(ChunkHead) + size + align;
    if (cap < want) cap = want;
    ChunkHead* c = (ChunkHead*)heap_alloc(cap);
    c->next = (ChunkHead*)m.chunks;
    c->size = cap;
    m.chunks = c;
    m.cap = cap;
    m.bytes += cap;
    at = align_up(sizeof(ChunkHead), align);
  }
  m.used = at + size;
  return (u8*)m.chunks + at;
}

void* cls_alloc(usize size, usize align) {
  return g_target ? chunk_alloc(*g_target, size, align) : arena_alloc(g_cls_arena, size, align);
}

// Allocations shared by every set (made while some set compiles) go to the process arena.
struct SharedAlloc {
  ClassMemory* saved;
  SharedAlloc() : saved(g_target) { g_target = nullptr; }
  ~SharedAlloc() { g_target = saved; }
};

template<typename T> T* cls_new_array(usize n) {
  if (n == 0) return nullptr;
  static_assert(IW_TRIVIAL_DTOR(T), "class memory is released without running destructors");
  T* p = (T*)cls_alloc(sizeof(T) * n, alignof(T));
  for (usize i = 0; i < n; i++) IW_NEW(p + i) T();
  return p;
}

template<typename T> const T* cls_copy(const T* src, usize n) {
  if (n == 0) return nullptr;
  T* p = (T*)cls_alloc(sizeof(T) * n, alignof(T));
  memcpy((void*)p, (const void*)src, n * sizeof(T));
  return p;
}

Str cls_str(Str s) {
  if (s.len() == 0) return {};
  char* p = (char*)cls_alloc(s.len() + 1, 1);
  memcpy(p, s.ptr, s.len());
  p[s.len()] = 0;
  return Str(p, s.len());
}

// ---------------------------------------------------------------------------------------------
// Custom property ids

struct VarTable {
  HashMap<Str, u16> ids;
  Array<Str> names;  // by id; 0 is unused
  Array<i16> token;  // by id: index in ui_tokens(), -1
  Array<u8> bit;     // by id: its bit in the read bloom filters (var_bloom_bit)
};

VarTable& vars() {
  static VarTable t;
  if (t.names.len == 0) {
    t.names.push(Str());
    t.bit.push(0);
  }
  return t;
}

// The bloom bit of a custom property. The anchored overlay variables (ui/overlay.cpp: generic and
// per name, such as --ui-tooltip-content-transform-origin) get bits 0 to 4, one per quantity, that
// no other variable takes: an anchored overlay publishes only the quantities its content reads,
// and a false positive there would render the content in every frame its anchor moves (the available
// height of a tooltip in a scrolled list). The others hash into the remaining 59.
u8 bloom_bit_of(Str name, u16 id) {
  if (starts_with(name, "--ui-")) {
    static constexpr Str kSuffixes[] = {"-transform-origin", "-available-width", "-available-height",
                                        "-anchor-width",     "-trigger-width",    "-anchor-height", "-trigger-height"};
    static constexpr u8 kBits[] = {0, 1, 2, 3, 3, 4, 4};
    for (u32 i = 0; i < IW_COUNT(kSuffixes); i++)
      if (ends_with(name, kSuffixes[i])) return kBits[i];
  }
  return (u8)(5 + (((u64)(u32)(id * 0x9E3779B1u) * 59) >> 32));
}

}  // namespace classes_impl

ClassMemory* classes_memory_target(ClassMemory* m) {
  ClassMemory* prev = classes_impl::g_target;
  classes_impl::g_target = m;
  return prev;
}

void classes_memory_free(ClassMemory* m) {
  using namespace classes_impl;
  for (ChunkHead* c = (ChunkHead*)m->chunks; c;) {
    ChunkHead* next = c->next;
    heap_free(c);
    c = next;
  }
  *m = ClassMemory();
}

u16 var_id(Str name) {
  using namespace classes_impl;
  VarTable& t = vars();
  if (u16* id = t.ids.find(name)) return *id;
  IW_CHECK(t.names.len < 0xFFFF);
  SharedAlloc shared;
  Str copy = cls_str(name);
  u16 id = (u16)t.names.len;
  t.names.push(copy);
  t.bit.push(bloom_bit_of(copy, id));
  t.ids.set(copy, id);
  return id;
}

Str var_name(u16 id) {
  using namespace classes_impl;
  VarTable& t = vars();
  return id < t.names.len ? t.names[id] : Str();
}

i32 var_token(u16 id) {
  using namespace classes_impl;
  VarTable& t = vars();
  if (t.token.len == 0) {
    // Built once: the token names get the first ids after any that exist already.
    t.token.push(-1);
    Slice<const ThemeToken> list = ui_tokens();
    for (u32 i = 0; i < list.len; i++) {
      ArenaScope scope(scratch());
      String name;
      name.append("--");
      name.append(cstr(list[i].name));
      u16 v = var_id(name.str());
      while (t.token.len <= v) t.token.push(-1);
      t.token[v] = (i16)i;
    }
  }
  return id < t.token.len ? t.token[id] : -1;
}

u64 var_bloom_bit(u16 id) {
  if (var_token(id) >= 0) return 0;
  const classes_impl::VarTable& t = classes_impl::vars();
  return id < t.bit.len ? 1ull << t.bit[id] : 0;
}

u32 var_default_texts(u16 id, Str out[2]) {
  i32 t = var_token(id);
  if (t >= 0) {
    const ThemeToken& tok = ui_tokens()[(u32)t];
    out[0] = cstr(tok.light);
    if (!tok.dark) return 1;
    out[1] = cstr(tok.dark);
    return 2;
  }
  Str v = theme_variable(var_name(id));
  if (v.empty()) return 0;
  out[0] = v;
  return 1;
}

namespace classes_impl {

// ---------------------------------------------------------------------------------------------
// Tailwind's property order (tailwindcss v4.3.5 src/property-order.ts): utilities with the same
// variants sort by the first property that differs.

constexpr const char* kPropertyOrder[] = {
    "container-type", "pointer-events", "visibility", "position", "inset", "inset-inline", "inset-block",
    "inset-inline-start", "inset-inline-end", "inset-block-start", "inset-block-end", "top", "right", "bottom",
    "left", "isolation", "z-index", "order", "grid-column", "grid-column-start", "grid-column-end", "grid-row",
    "grid-row-start", "grid-row-end", "float", "clear", "--iw-container-component", "margin", "margin-inline",
    "margin-block", "margin-inline-start", "margin-inline-end", "margin-block-start", "margin-block-end",
    "margin-top", "margin-right", "margin-bottom", "margin-left", "box-sizing", "display", "field-sizing",
    "aspect-ratio", "height", "max-height", "min-height", "width", "max-width", "min-width", "flex",
    "flex-shrink", "flex-grow", "flex-basis", "table-layout", "caption-side", "border-collapse", "border-spacing",
    "transform-origin", "translate", "--iw-translate-x", "--iw-translate-y", "--iw-translate-z", "scale",
    "--iw-scale-x", "--iw-scale-y", "--iw-scale-z", "rotate", "--iw-rotate-x", "--iw-rotate-y", "--iw-rotate-z",
    "--iw-skew-x", "--iw-skew-y", "transform", "zoom", "animation", "cursor", "touch-action", "--iw-pan-x",
    "--iw-pan-y", "--iw-pinch-zoom", "resize", "scroll-snap-type", "--iw-scroll-snap-strictness",
    "scroll-snap-align", "scroll-snap-stop", "scroll-margin", "scroll-margin-inline", "scroll-margin-block",
    "scroll-margin-inline-start", "scroll-margin-inline-end", "scroll-margin-block-start",
    "scroll-margin-block-end", "scroll-margin-top", "scroll-margin-right", "scroll-margin-bottom",
    "scroll-margin-left", "scroll-padding", "scroll-padding-inline", "scroll-padding-block",
    "scroll-padding-inline-start", "scroll-padding-inline-end", "scroll-padding-block-start",
    "scroll-padding-block-end", "scroll-padding-top", "scroll-padding-right", "scroll-padding-bottom",
    "scroll-padding-left", "scrollbar-width", "scrollbar-color", "scrollbar-gutter", "list-style-position",
    "list-style-type", "list-style-image", "appearance", "columns", "break-before", "break-inside", "break-after",
    "grid-auto-columns", "grid-auto-flow", "grid-auto-rows", "grid-template-columns", "grid-template-rows",
    "flex-direction", "flex-wrap", "place-content", "place-items", "align-content", "align-items",
    "justify-content", "justify-items", "gap", "column-gap", "row-gap", "--iw-space-x-reverse",
    "--iw-space-y-reverse", "divide-x-width", "divide-y-width", "--iw-divide-y-reverse", "divide-style",
    "divide-color", "place-self", "align-self", "justify-self", "overflow", "overflow-x", "overflow-y",
    "overscroll-behavior", "overscroll-behavior-x", "overscroll-behavior-y", "scroll-behavior", "border-radius",
    "border-start-radius", "border-end-radius", "border-top-radius", "border-right-radius",
    "border-bottom-radius", "border-left-radius", "border-start-start-radius", "border-start-end-radius",
    "border-end-end-radius", "border-end-start-radius", "border-top-left-radius", "border-top-right-radius",
    "border-bottom-right-radius", "border-bottom-left-radius", "border-width", "border-inline-width",
    "border-block-width", "border-inline-start-width", "border-inline-end-width", "border-block-start-width",
    "border-block-end-width", "border-top-width", "border-right-width", "border-bottom-width", "border-left-width",
    "border-style", "border-inline-style", "border-block-style", "border-inline-start-style",
    "border-inline-end-style", "border-block-start-style", "border-block-end-style", "border-top-style",
    "border-right-style", "border-bottom-style", "border-left-style", "border-color", "border-inline-color",
    "border-block-color", "border-inline-start-color", "border-inline-end-color", "border-block-start-color",
    "border-block-end-color", "border-top-color", "border-right-color", "border-bottom-color", "border-left-color",
    "background-color", "background-image", "--iw-gradient-position", "--iw-gradient-stops",
    "--iw-gradient-via-stops", "--iw-gradient-from", "--iw-gradient-from-position", "--iw-gradient-via",
    "--iw-gradient-via-position", "--iw-gradient-to", "--iw-gradient-to-position", "mask-image", "--iw-mask-top",
    "--iw-mask-top-from-color", "--iw-mask-top-from-position", "--iw-mask-top-to-color",
    "--iw-mask-top-to-position", "--iw-mask-right", "--iw-mask-right-from-color", "--iw-mask-right-from-position",
    "--iw-mask-right-to-color", "--iw-mask-right-to-position", "--iw-mask-bottom", "--iw-mask-bottom-from-color",
    "--iw-mask-bottom-from-position", "--iw-mask-bottom-to-color", "--iw-mask-bottom-to-position",
    "--iw-mask-left", "--iw-mask-left-from-color", "--iw-mask-left-from-position", "--iw-mask-left-to-color",
    "--iw-mask-left-to-position", "--iw-mask-linear", "--iw-mask-linear-position", "--iw-mask-linear-from-color",
    "--iw-mask-linear-from-position", "--iw-mask-linear-to-color", "--iw-mask-linear-to-position",
    "--iw-mask-radial", "--iw-mask-radial-shape", "--iw-mask-radial-size", "--iw-mask-radial-position",
    "--iw-mask-radial-from-color", "--iw-mask-radial-from-position", "--iw-mask-radial-to-color",
    "--iw-mask-radial-to-position", "--iw-mask-conic", "--iw-mask-conic-position", "--iw-mask-conic-from-color",
    "--iw-mask-conic-from-position", "--iw-mask-conic-to-color", "--iw-mask-conic-to-position",
    "box-decoration-break", "background-size", "background-attachment", "background-clip", "background-position",
    "background-repeat", "background-origin", "mask-composite", "mask-mode", "mask-type", "mask-size", "mask-clip",
    "mask-position", "mask-repeat", "mask-origin", "fill", "stroke", "stroke-width", "object-fit",
    "object-position", "padding", "padding-inline", "padding-block", "padding-inline-start", "padding-inline-end",
    "padding-block-start", "padding-block-end", "padding-top", "padding-right", "padding-bottom", "padding-left",
    "text-align", "text-indent", "vertical-align", "font-family", "font-feature-settings", "font-size",
    "line-height", "font-weight", "letter-spacing", "text-wrap", "overflow-wrap", "word-break", "text-overflow",
    "text-box-trim", "text-box-edge", "hyphens", "white-space", "tab-size", "color", "text-transform", "font-style",
    "font-stretch", "font-variant-numeric", "text-decoration-line", "text-decoration-color", "text-decoration-style",
    "text-decoration-thickness", "text-underline-offset", "-webkit-font-smoothing", "placeholder-color",
    "caret-color", "accent-color", "color-scheme", "opacity", "background-blend-mode", "mix-blend-mode",
    "box-shadow", "--iw-shadow", "--iw-shadow-color", "--iw-ring-shadow", "--iw-ring-color", "--iw-inset-shadow",
    "--iw-inset-shadow-color", "--iw-inset-ring-shadow", "--iw-inset-ring-color", "--iw-ring-offset-width",
    "--iw-ring-offset-color", "outline", "outline-width", "outline-offset", "outline-color", "--iw-blur",
    "--iw-brightness", "--iw-contrast", "--iw-drop-shadow", "--iw-grayscale", "--iw-hue-rotate", "--iw-invert",
    "--iw-saturate", "--iw-sepia", "filter", "--iw-backdrop-blur", "--iw-backdrop-brightness",
    "--iw-backdrop-contrast", "--iw-backdrop-grayscale", "--iw-backdrop-hue-rotate", "--iw-backdrop-invert",
    "--iw-backdrop-opacity", "--iw-backdrop-saturate", "--iw-backdrop-sepia", "backdrop-filter",
    "transition-property", "transition-behavior", "transition-delay", "transition-duration",
    "transition-timing-function", "will-change", "contain", "content", "forced-color-adjust",
};
constexpr u16 kPropertyOrderCount = (u16)IW_COUNT(kPropertyOrder);

constexpr bool ce_streq(const char* a, const char* b) {
  while (*a && *a == *b) a++, b++;
  return *a == *b;
}
u16 po_unknown_property();
// Compile-time index of a CSS property in the compiler's order (a typo fails to compile).
consteval u16 po(const char* name) {
  for (u16 i = 0; i < kPropertyOrderCount; i++)
    if (ce_streq(kPropertyOrder[i], name)) return i;
  return po_unknown_property();  // not a constant expression: an unknown name fails to compile
}
constexpr u16 kNoOrder = 0xFFFF;

}  // namespace classes_impl

u16 utility_property_order(Str css_property) {
  using namespace classes_impl;
  for (u16 i = 0; i < kPropertyOrderCount; i++)
    if (css_property == cstr(kPropertyOrder[i])) return i;
  return kNoOrder;
}

namespace classes_impl {

// ---------------------------------------------------------------------------------------------
// String helpers

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

Str trim(Str s) {
  while (s.len() && is_space(s[0])) s = sub(s, 1);
  while (s.len() && is_space(s[s.len() - 1])) s = {s.ptr, s.len() - 1};
  return s;
}

bool eq_nocase(Str a, Str b) {
  if (a.len() != b.len()) return false;
  for (usize i = 0; i < a.len(); i++)
    if (lower(a[i]) != lower(b[i])) return false;
  return true;
}

// Splits s on sep outside brackets, parentheses and quotes (the compiler's segment()). Returns the
// count; parts beyond max are not written (the count still tells).
u32 segment(Str s, char sep, Str* out, u32 max) {
  u32 n = 0;
  i32 depth = 0;
  char quote = 0;
  usize start = 0;
  for (usize i = 0; i < s.len(); i++) {
    char c = s[i];
    if (c == '\\' && i + 1 < s.len()) {
      i++;
      continue;
    }
    if (quote) {
      if (c == quote) quote = 0;
      continue;
    }
    if (c == '"' || c == '\'') quote = c;
    else if (c == '(' || c == '[' || c == '{') depth++;
    else if ((c == ')' || c == ']' || c == '}') && depth > 0) depth--;
    else if (c == sep && depth == 0) {
      if (n < max) out[n] = sub(s, start, i - start);
      n++;
      start = i + 1;
    }
  }
  if (n < max) out[n] = sub(s, start);
  return n + 1;
}

// Last index of c outside brackets/parentheses, or -1.
isize last_top_level(Str s, char c) {
  i32 depth = 0;
  isize at = -1;
  for (usize i = 0; i < s.len(); i++) {
    char ch = s[i];
    if (ch == '\\') {
      i++;
      continue;
    }
    if (ch == '(' || ch == '[') depth++;
    else if ((ch == ')' || ch == ']') && depth > 0) depth--;
    else if (ch == c && depth == 0) at = (isize)i;
  }
  return at;
}

// the compiler's decodeArbitraryValue: underscores become spaces (\_ stays an underscore), except in
// url() and the first argument of var(). Writes into scratch.
Str decode_arbitrary(Str in) {
  char* out = arena_array<char>(scratch(), in.len() + 1);
  usize n = 0;
  // Per open parenthesis: 0 decode, 1 keep (url), 2 keep until the first comma (var name).
  u8 frames[32];
  u32 depth = 0;
  for (usize i = 0; i < in.len(); i++) {
    char c = in[i];
    if (c == '\\' && i + 1 < in.len() && in[i + 1] == '_') {
      out[n++] = '_';
      i++;
      continue;
    }
    if (c == '(') {
      u8 kind = 0;
      Str before = sub(in, 0, i);
      if (ends_with(before, "url")) kind = 1;
      else if (ends_with(before, "var")) kind = 2;
      if (depth < IW_COUNT(frames)) frames[depth] = kind;
      depth++;
    } else if (c == ')') {
      if (depth) depth--;
    } else if (c == ',' && depth && depth <= IW_COUNT(frames) && frames[depth - 1] == 2) {
      frames[depth - 1] = 0;
    }
    bool keep = false;
    for (u32 d = 0; d < depth && d < IW_COUNT(frames); d++)
      if (frames[d] == 1 || (d == depth - 1 && frames[d] == 2)) keep = true;
    out[n++] = (c == '_' && !keep) ? ' ' : c;
  }
  out[n] = 0;
  return Str(out, n);
}

// A number with an optional unit. Accepts the compiler's bare values ("1.5", "-2", ".5").
struct Num {
  f64 v = 0;
  Str unit;
};

constexpr i32 kMaxGridLine = 1000;
constexpr u32 kMaxExprDepth = 16;

i32 clamp_i32(f64 v) {
  if (!(v == v)) return 0;
  if (v >= (f64)INT32_MAX) return INT32_MAX;
  if (v <= (f64)INT32_MIN) return INT32_MIN;
  return (i32)v;
}

bool parse_num(Str s, Num* out) {
  usize i = 0;
  f64 sign = 1;
  if (i < s.len() && (s[i] == '+' || s[i] == '-')) sign = s[i++] == '-' ? -1 : 1;
  f64 v = 0;
  bool digits = false;
  while (i < s.len() && is_digit(s[i])) v = v * 10 + (s[i++] - '0'), digits = true;
  if (i < s.len() && s[i] == '.') {
    i++;
    f64 scale = 0.1;
    while (i < s.len() && is_digit(s[i])) v += (s[i++] - '0') * scale, scale *= 0.1, digits = true;
  }
  if (!digits) return false;
  if (i + 1 < s.len() && (s[i] == 'e' || s[i] == 'E') && (is_digit(s[i + 1]) || ((s[i + 1] == '-' || s[i + 1] == '+') && i + 2 < s.len() && is_digit(s[i + 2])))) {
    usize j = i + 1;
    i32 es = 1, e = 0;
    if (s[j] == '-' || s[j] == '+') es = s[j++] == '-' ? -1 : 1;
    while (j < s.len() && is_digit(s[j])) {
      if (e < 10000) e = e * 10 + (s[j] - '0');
      j++;
    }
    f64 scale = pow(10.0, es * e);
    if (v == 0 || scale == 0) v = 0;
    else v *= scale;
    i = j;
  }
  out->v = sign * v;
  out->unit = sub(s, i);
  return true;
}

bool parse_number(Str s, f64* out) {
  Num n;
  if (!parse_num(trim(s), &n) || !n.unit.empty()) return false;
  *out = n.v;
  return true;
}

// the compiler's isPositiveInteger: digits only.
bool is_positive_integer(Str s) {
  if (s.empty()) return false;
  for (char c : s)
    if (!is_digit(c)) return false;
  return true;
}

// the compiler's isMultipleOf(value, 0.25) with canonical formatting (no leading or trailing zeros).
bool is_quarter_multiple(Str s, f64* out) {
  if (s.empty() || s.len() > 12) return false;
  f64 v;
  if (!parse_number(s, &v) || v < 0) return false;
  if (fmod(v * 4, 1.0) != 0) return false;
  // String(Number(value)) === value: reject "01", "1.0", ".5", "+1", "1e2".
  if (s[0] == '+' || s[0] == '.' || (s.len() > 1 && s[0] == '0' && s[1] != '.')) return false;
  isize dot = find(s, '.');
  if (dot >= 0 && (s[s.len() - 1] == '0' || s[s.len() - 1] == '.')) return false;
  for (char c : s)
    if (c == 'e' || c == 'E') return false;
  *out = v;
  return true;
}

// ---------------------------------------------------------------------------------------------
// Lengths and expressions

constexpr LinLen lin_pct(f32 v) { return {.pct = v, .percent_term = true}; }

// Unit conversion into a LinLen. Returns false for unknown units.
bool unit_len(f64 v, Str unit, LinLen* out) {
  *out = {};
  f32 f = (f32)v;
  if (unit.empty()) {
    if (v != 0) return false;  // only 0 may omit the unit
    return true;
  }
  if (unit == "px") out->px = f;
  else if (unit == "rem") out->px = f * kRemPx;
  else if (unit == "em") out->em = f;
  else if (unit == "%") *out = lin_pct(f);
  else if (unit == "vw" || unit == "svw" || unit == "lvw" || unit == "dvw" || unit == "vi" || unit == "svi" ||
           unit == "lvi" || unit == "dvi")
    out->vw = f;
  else if (unit == "vh" || unit == "svh" || unit == "lvh" || unit == "dvh" || unit == "vb" || unit == "svb" ||
           unit == "lvb" || unit == "dvb")
    out->vh = f;
  else if (unit == "ch") out->em = f * 0.5f;  // approximation: the "0" advance is about half an em
  else if (unit == "ex") out->em = f * 0.5f;
  else if (unit == "lh") out->em = f * 1.5f;  // approximation: line-height normal
  else if (unit == "pt") out->px = f * (4.0f / 3);
  else if (unit == "pc") out->px = f * 16;
  else if (unit == "in") out->px = f * 96;
  else if (unit == "cm") out->px = f * (96 / 2.54f);
  else if (unit == "mm") out->px = f * (96 / 25.4f);
  else if (unit == "Q") out->px = f * (96 / 101.6f);
  else return false;
  return true;
}

bool lin_only_px(LinLen a) { return a.pct == 0 && a.em == 0 && a.vw == 0 && a.vh == 0; }

Expr* new_expr(ExprOp op) {
  Expr* e = arena_new<Expr>(scratch());
  e->op = op;
  return e;
}

Expr* const_expr(LinLen v, bool number) {
  Expr* e = new_expr(ExprOp::Const);
  e->len = v;
  e->number = number;
  return e;
}

// Recursive descent over calc() syntax. Values fold to constants whenever no var() is involved.
struct ExprParser {
  Str s;
  usize i = 0;
  bool ok = true;
  bool inline_theme = false;  // substitute utility theme variables (var(--spacing)) now
  u32 depth = 0;

  void ws() {
    while (i < s.len() && is_space(s[i])) i++;
  }
  bool eat(char c) {
    ws();
    if (i < s.len() && s[i] == c) {
      i++;
      return true;
    }
    return false;
  }
  bool word(Str w) {
    ws();
    if (s.len() - i >= w.len() + 1 && eq_nocase(sub(s, i, w.len()), w) && s[i + w.len()] == '(') {
      i += w.len() + 1;
      return true;
    }
    return false;
  }

  const Expr* fold(ExprOp op, const Expr* a, const Expr* b) {
    if (!a || !b) return ok = false, nullptr;
    bool ca = a->op == ExprOp::Const, cb = b->op == ExprOp::Const;
    if (ca && cb) {
      switch (op) {
        case ExprOp::Add:
        case ExprOp::Sub:
          if (a->number != b->number) {
            // calc(100% - 0) and friends: a bare zero adds nothing.
            if (b->number && b->len.px == 0) return a;
            if (a->number && a->len.px == 0) return op == ExprOp::Add ? b : const_expr(lin_scale(b->len, -1), false);
            return ok = false, nullptr;
          }
          return const_expr(lin_add(a->len, b->len, op == ExprOp::Add ? 1.f : -1.f), a->number);
        case ExprOp::Mul:
          if (a->number) return const_expr(lin_scale(b->len, a->len.px), b->number);
          if (b->number) return const_expr(lin_scale(a->len, b->len.px), false);
          return ok = false, nullptr;
        case ExprOp::Div:
          if (!b->number || b->len.px == 0) return ok = false, nullptr;
          return const_expr(lin_scale(a->len, 1 / b->len.px), a->number);
        default:
          break;
      }
    }
    Expr* e = new_expr(op);
    e->a = a;
    e->b = b;
    return e;
  }

  const Expr* sum() {
    if (depth > kMaxExprDepth) return ok = false, nullptr;
    depth++;
    const Expr* a = product();
    for (; ok;) {
      ws();
      if (i < s.len() && (s[i] == '+' || s[i] == '-')) {
        ExprOp op = s[i] == '+' ? ExprOp::Add : ExprOp::Sub;
        i++;
        a = fold(op, a, product());
      } else {
        break;
      }
    }
    depth--;
    return a;
  }
  const Expr* product() {
    const Expr* a = unary();
    for (; ok;) {
      ws();
      if (i < s.len() && (s[i] == '*' || s[i] == '/')) {
        ExprOp op = s[i] == '*' ? ExprOp::Mul : ExprOp::Div;
        i++;
        a = fold(op, a, unary());
      } else {
        return a;
      }
    }
    return a;
  }
  const Expr* unary() {
    ws();
    if (i < s.len() && s[i] == '-' && !(i + 1 < s.len() && s[i + 1] == '-')) {
      // A sign directly on a number is part of the number; otherwise -(x) is -1 * x.
      if (i + 1 < s.len() && (is_digit(s[i + 1]) || s[i + 1] == '.')) return primary();
      if (depth > kMaxExprDepth) return ok = false, nullptr;
      i++;
      depth++;
      const Expr* r = fold(ExprOp::Mul, const_expr({-1, 0, 0, 0, 0}, true), unary());
      depth--;
      return r;
    }
    if (i < s.len() && s[i] == '+') i++;
    return primary();
  }
  const Expr* args_minmax(ExprOp op) {
    const Expr* acc = sum();
    while (ok && eat(',')) {
      const Expr* b = sum();
      if (!acc || !b) return ok = false, nullptr;
      if (acc->op == ExprOp::Const && b->op == ExprOp::Const && acc->number == b->number && lin_only_px(acc->len) &&
          lin_only_px(b->len)) {
        f32 v = op == ExprOp::Min ? min(acc->len.px, b->len.px) : max(acc->len.px, b->len.px);
        acc = const_expr({.px = v, .percent_term = acc->len.percent_term || b->len.percent_term}, acc->number);
      } else {
        Expr* e = new_expr(op);
        e->a = acc;
        e->b = b;
        acc = e;
      }
    }
    if (!eat(')')) ok = false;
    return acc;
  }
  const Expr* primary() {
    ws();
    if (i >= s.len()) return ok = false, nullptr;
    if (s[i] == '(') {
      i++;
      const Expr* e = sum();
      if (!eat(')')) ok = false;
      return e;
    }
    if (word("calc")) {
      const Expr* e = sum();
      if (!eat(')')) ok = false;
      return e;
    }
    if (word("min")) return args_minmax(ExprOp::Min);
    if (word("max")) return args_minmax(ExprOp::Max);
    if (word("clamp")) {
      const Expr* lo = sum();
      if (!eat(',')) return ok = false, nullptr;
      const Expr* v = sum();
      if (!eat(',')) return ok = false, nullptr;
      const Expr* hi = sum();
      if (!eat(')') || !lo || !v || !hi) return ok = false, nullptr;
      if (lo->op == ExprOp::Const && v->op == ExprOp::Const && hi->op == ExprOp::Const && lin_only_px(lo->len) &&
          lin_only_px(v->len) && lin_only_px(hi->len))
        return const_expr({.px = max(lo->len.px, min(v->len.px, hi->len.px)),
                           .percent_term = lo->len.percent_term || v->len.percent_term || hi->len.percent_term}, v->number);
      Expr* e = new_expr(ExprOp::Clamp);
      e->a = lo, e->b = v, e->c = hi;
      return e;
    }
    if (word("--spacing")) {
      const Expr* e = sum();
      if (!eat(')')) ok = false;
      return fold(ExprOp::Mul, e, const_expr({kSpacingPx, 0, 0, 0, 0}, false));
    }
    if (word("var")) {
      ws();
      usize start = i;
      while (i < s.len() && s[i] != ',' && s[i] != ')' && !is_space(s[i])) i++;
      Str name = sub(s, start, i - start);
      if (!starts_with(name, "--")) return ok = false, nullptr;
      Str theme = inline_theme ? theme_variable(name) : Str();
      if (!theme.empty() && find(theme, Str("var(")) < 0) {
        ExprParser tp{theme, 0, true, false, depth};
        const Expr* te = tp.sum();
        tp.ws();
        if (!tp.ok || !te || tp.i != tp.s.len()) return ok = false, nullptr;
        while (i < s.len() && s[i] != ')') i++;  // skip a fallback
        if (!eat(')')) ok = false;
        return te;
      }
      Expr* e = new_expr(ExprOp::Var);
      e->var = var_id(name);
      if (eat(',')) {
        ws();
        if (i < s.len() && s[i] == ')') e->a = nullptr;  // var(--x,) : empty fallback
        else e->a = sum();
      }
      if (!eat(')')) ok = false;
      return e;
    }
    usize start = i;
    if (s[i] == '-' || s[i] == '+') i++;
    while (i < s.len() && (is_digit(s[i]) || s[i] == '.')) i++;
    if (i < s.len() && (s[i] == 'e' || s[i] == 'E') && i + 1 < s.len() && (is_digit(s[i + 1]) || s[i + 1] == '-'))
      for (i += 2; i < s.len() && is_digit(s[i]); i++) {
      }
    while (i < s.len() && (is_alpha(s[i]) || s[i] == '%')) i++;
    Num n;
    if (!parse_num(sub(s, start, i - start), &n)) return ok = false, nullptr;
    if (n.unit.empty()) return const_expr({(f32)n.v, 0, 0, 0, 0}, true);
    LinLen l;
    if (!unit_len(n.v, n.unit, &l)) return ok = false, nullptr;
    return const_expr(l, false);
  }
};

const Expr* parse_expr(Str s, bool inline_theme = false) {
  ExprParser p{trim(s)};
  p.inline_theme = inline_theme;
  const Expr* e = p.sum();
  p.ws();
  if (!p.ok || !e || p.i != p.s.len()) return nullptr;
  return e;
}

bool expr_depth_ok(const Expr* e, u32 depth = 0) {
  if (!e) return true;
  if (depth > kMaxExprDepth) return false;
  return expr_depth_ok(e->a, depth + 1) && expr_depth_ok(e->b, depth + 1) && expr_depth_ok(e->c, depth + 1);
}

const Expr* persist_expr_node(const Expr* e) {
  if (!e) return nullptr;
  Expr* c = cls_new_array<Expr>(1);
  *c = *e;
  c->a = persist_expr_node(e->a);
  c->b = persist_expr_node(e->b);
  c->c = persist_expr_node(e->c);
  return c;
}

// Copies an expression tree from scratch into the class arena.
const Expr* persist_expr(const Expr* e) {
  if (!e || !expr_depth_ok(e)) return nullptr;
  return persist_expr_node(e);
}

// A <length-percentage> or a sizing keyword. kind: LenKind of the result; expr is set (persisted)
// when the value needs the cascade (var(), min() of mixed units...).
struct LenVal {
  LenKind kind = LenKind::Fixed;
  LinLen len;
  const Expr* expr = nullptr;
};

bool parse_length(Str v, LenVal* out, bool allow_number = false, bool inline_theme = false) {
  v = trim(v);
  *out = {};
  if (v == "auto") return (out->kind = LenKind::Auto), true;
  if (v == "none") return (out->kind = LenKind::None), true;
  if (v == "min-content") return (out->kind = LenKind::MinContent), true;
  if (v == "max-content") return (out->kind = LenKind::MaxContent), true;
  if (v == "fit-content") return (out->kind = LenKind::FitContent), true;
  const Expr* e = parse_expr(v, inline_theme);
  if (!e) return false;
  if (e->op == ExprOp::Const) {
    if (e->number && !(allow_number || e->len.px == 0)) return false;
    out->len = e->len;
    return true;
  }
  out->expr = persist_expr(e);
  return out->expr != nullptr;
}

// ---------------------------------------------------------------------------------------------
// Colors

// color_exact's table: the colors by id - 1, and the ids by the colors' bits.
struct ExactOklab {
  f32 lab[3];  // finite, no -0: equal colors hash the same
};
IW_INLINE bool operator==(const ExactOklab& a, const ExactOklab& b) {
  return a.lab[0] == b.lab[0] && a.lab[1] == b.lab[1] && a.lab[2] == b.lab[2];
}
IW_INLINE u64 hash_of(const ExactOklab& k) { return hash_bytes(k.lab, sizeof k.lab); }
struct ExactColors {
  Array<ExactOklab> colors;
  HashMap<ExactOklab, u16> ids;
};
ExactColors& exact_colors() {
  static ExactColors t;
  return t;
}

ColorVal color_fixed(Color c) {
  ColorVal v;
  v.kind = ColorKind::Fixed;
  v.fixed = c;
  return v;
}

// A fixed color from CSS text: clipped to sRGB, and its exact Oklab when that clips.
bool color_fixed_css(Str css, ColorVal* out) {
  Color c;
  if (!parse_color(css, &c)) return false;
  *out = color_fixed(c);
  f32 lab[3];
  if (parse_color_oklab(css, lab)) out->var = color_exact_id(lab);
  return true;
}

ColorVal color_var(u16 id, const ColorVal* fallback = nullptr) {
  ColorVal v;
  v.kind = ColorKind::Var;
  v.var = id;
  v.fallback = fallback;
  return v;
}

// Parses a CSS color value at compile time: fixed colors, currentColor, inherit, transparent,
// var(--x[, fallback]) and color-mix(in <space>, X N%, transparent) (the compiler's opacity form).
bool parse_color_value(Str s, ColorVal* out) {
  s = trim(s);
  if (s.empty()) return false;
  if (eq_nocase(s, "currentcolor")) {
    *out = {};
    out->kind = ColorKind::Current;
    return true;
  }
  if (s == "inherit") {
    *out = {};
    out->kind = ColorKind::Inherit;
    return true;
  }
  if (starts_with(s, "var(") && s[s.len() - 1] == ')') {
    Str inner = sub(s, 4, s.len() - 5);
    Str parts[2];
    u32 n = segment(inner, ',', parts, 2);
    Str name = trim(parts[0]);
    if (!starts_with(name, "--")) return false;
    ColorVal* fb = nullptr;
    if (n >= 2) {
      Str rest = trim(sub(inner, parts[0].len() + 1));
      ColorVal f;
      if (!rest.empty() && parse_color_value(rest, &f)) {
        fb = cls_new_array<ColorVal>(1);
        *fb = f;
      }
    }
    *out = color_var(var_id(name), fb);
    return true;
  }
  if (starts_with(s, "color-mix(") && s[s.len() - 1] == ')') {
    Str parts[4];
    u32 n = segment(sub(s, 10, s.len() - 11), ',', parts, 4);
    if (n != 3) return false;
    Str space = trim(parts[0]);
    // Each color with an optional percentage ("var(--foreground) 5%").
    ColorVal cols[2];
    f64 pct[2] = {-1, -1};
    for (u32 k = 0; k < 2; k++) {
      Str a = trim(parts[k + 1]);
      isize sp = last_top_level(a, ' ');
      if (sp >= 0) {
        Num num;
        if (parse_num(trim(sub(a, (usize)sp + 1)), &num) && num.unit == "%") {
          pct[k] = num.v;
          a = trim(sub(a, 0, (usize)sp));
        }
      }
      if (!parse_color_value(a, &cols[k])) return false;
    }
    if (pct[0] < 0 && pct[1] < 0) pct[0] = pct[1] = 50;
    else if (pct[0] < 0) pct[0] = 100 - pct[1];
    else if (pct[1] < 0) pct[1] = 100 - pct[0];
    f64 sum = pct[0] + pct[1];
    if (sum <= 0) return false;
    // Mixing with transparent keeps the color and scales its alpha (the compiler's opacity modifier).
    if (cols[1].kind == ColorKind::Fixed && cols[1].fixed.a == 0) {
      *out = cols[0];
      out->alpha *= (f32)clamp(pct[0] / 100, 0.0, 1.0);
      return true;
    }
    ColorVal* pair = cls_new_array<ColorVal>(2);
    pair[0] = cols[0];
    pair[1] = cols[1];
    *out = {};
    out->kind = ColorKind::Mix;
    out->fallback = pair;
    out->mix = (f32)(pct[1] / sum);
    out->var = find(space, Str("srgb")) >= 0 ? 1 : 0;
    if (sum < 100) out->alpha = (f32)(sum / 100);
    return true;
  }
  return color_fixed_css(s, out);
}

// the compiler's opacity modifier: "50" (multiple of 0.25, percent), "[0.15]", "[15%]", "(--x)",
// "[var(--x,40%)]". Returns false for invalid modifiers. var_alpha receives the variable of the
// var() forms and var_fallback its fallback as a factor (< 0 when there is none).
bool parse_alpha_modifier(Str mod, f32* alpha, u16* var_alpha, f32* var_fallback = nullptr) {
  *var_alpha = 0;
  if (var_fallback) *var_fallback = -1;
  if (mod.empty()) return (*alpha = 1), true;
  if (mod[0] == '[' && mod[mod.len() - 1] == ']') {
    ArenaScope scope(scratch());
    Str v = trim(decode_arbitrary(sub(mod, 1, mod.len() - 2)));
    Num n;
    if (starts_with(v, "var(") && v[v.len() - 1] == ')') {
      Str inner = sub(v, 4, v.len() - 5);
      isize comma = find(inner, ',');
      Str name = trim(comma < 0 ? inner : sub(inner, 0, (usize)comma));
      if (!starts_with(name, "--")) return false;
      *var_alpha = var_id(name);
      *alpha = 1;
      if (comma >= 0) {
        // color-mix() takes a percentage: anything else makes the declaration invalid.
        if (!parse_num(trim(sub(inner, (usize)comma + 1)), &n) || n.unit != "%") return false;
        if (var_fallback) *var_fallback = (f32)clamp(n.v / 100, 0.0, 1.0);
      }
      return true;
    }
    if (!parse_num(v, &n)) return false;
    if (n.unit == "%") *alpha = (f32)clamp(n.v / 100, 0.0, 1.0);
    else if (n.unit.empty()) *alpha = (f32)clamp(n.v, 0.0, 1.0);
    else return false;
    return true;
  }
  if (mod[0] == '(' && mod[mod.len() - 1] == ')') {
    Str name = sub(mod, 1, mod.len() - 2);
    if (!starts_with(name, "--")) return false;
    *var_alpha = var_id(name);
    *alpha = 1;
    return true;
  }
  f64 v;
  if (!is_quarter_multiple(mod, &v)) return false;
  *alpha = (f32)clamp(v / 100, 0.0, 1.0);
  return true;
}

// Applies an opacity modifier to a color: a factor, or the color at a variable's opacity.
bool apply_alpha_modifier(Str mod, ColorVal* col) {
  f32 a, fallback;
  u16 var_alpha;
  if (!parse_alpha_modifier(mod, &a, &var_alpha, &fallback)) return false;
  if (!var_alpha) {
    col->alpha *= a;
    return true;
  }
  ColorVal* base = cls_new_array<ColorVal>(1);
  *base = *col;
  ColorVal v;
  v.kind = ColorKind::VarAlpha;
  v.var = var_alpha;
  v.fallback = base;
  v.mix = fallback;
  *col = v;
  return true;
}

// ---------------------------------------------------------------------------------------------
// Shadows: "0 1px 2px 0 rgb(0 0 0 / 0.05)", lists separated by commas, optional inset.

bool parse_shadow_list(Str s, Array<ShadowLayer>* out, bool force_inset = false) {
  Str layers[8];
  u32 n = segment(trim(s), ',', layers, 8);
  if (n > 8) return false;
  for (u32 i = 0; i < n; i++) {
    Str parts[8];
    u32 m = segment(trim(layers[i]), ' ', parts, 8);
    if (m > 8) return false;
    ShadowLayer l;
    l.inset = force_inset;
    f32 lens[4] = {};
    u32 nlen = 0;
    bool has_color = false;
    for (u32 k = 0; k < m; k++) {
      Str p = trim(parts[k]);
      if (p.empty()) continue;
      if (p == "inset") {
        l.inset = true;
        continue;
      }
      LenVal lv;
      if (nlen < 4 && parse_length(p, &lv) && lv.kind == LenKind::Fixed && !lv.expr && lv.len.pct == 0) {
        lens[nlen++] = lv.len.px + lv.len.em * 16;
        continue;
      }
      ColorVal c;
      if (!has_color && parse_color_value(p, &c)) {
        l.color = c;
        has_color = true;
        continue;
      }
      return false;
    }
    if (nlen < 2) return false;
    l.x = lens[0], l.y = lens[1], l.blur = lens[2], l.spread = lens[3];
    if (!has_color) l.color.kind = ColorKind::Current;
    l.replaceable = true;
    out->push(l);
  }
  return true;
}

ShadowValue persist_shadows(const Array<ShadowLayer>& layers) {
  return {cls_copy(layers.data, layers.len), (u16)layers.len};
}

// ---------------------------------------------------------------------------------------------
// Grid tracks: "repeat(3, minmax(0, 1fr))", "auto 1fr", "[0_1fr]" (arbitrary values have spaces).

bool parse_breadth(Str s, Breadth* out) {
  s = trim(s);
  *out = {};
  if (s == "auto") return (out->kind = BreadthKind::Auto), true;
  if (s == "min-content") return (out->kind = BreadthKind::MinContent), true;
  if (s == "max-content") return (out->kind = BreadthKind::MaxContent), true;
  Num n;
  if (parse_num(s, &n) && n.unit == "fr") {
    out->kind = BreadthKind::Fr;
    out->fr = (f32)n.v;
    return true;
  }
  // Tracks keep px + pct (TrackList is interned at compile time): em counts as 16px, var() fails.
  LenVal lv;
  if (!parse_length(s, &lv, false, true) || lv.kind != LenKind::Fixed || lv.expr) return false;
  out->kind = BreadthKind::Length;
  out->len = len_px(lv.len.px + lv.len.em * kRemPx);
  out->len.pct = lv.len.pct;
  out->len.zero_pct = lv.len.pct == 0 && lv.len.percent_term;
  return true;
}

bool parse_track(Str s, Track* out) {
  s = trim(s);
  if (starts_with(s, "minmax(") && s[s.len() - 1] == ')') {
    Str parts[2];
    if (segment(sub(s, 7, s.len() - 8), ',', parts, 2) != 2) return false;
    return parse_breadth(parts[0], &out->min) && parse_breadth(parts[1], &out->max);
  }
  if (starts_with(s, "fit-content(") && s[s.len() - 1] == ')') {
    Breadth b;
    if (!parse_breadth(sub(s, 12, s.len() - 13), &b) || b.kind != BreadthKind::Length) return false;
    out->min.kind = BreadthKind::Auto;
    out->max.kind = BreadthKind::FitContent;
    out->max.len = b.len;
    return true;
  }
  Breadth b;
  if (!parse_breadth(s, &b)) return false;
  if (b.kind == BreadthKind::Fr) {
    out->min.kind = BreadthKind::Auto;  // 1fr is minmax(auto, 1fr)
    out->max = b;
  } else {
    out->min = out->max = b;
  }
  return true;
}

struct TrackListB {
  Track tracks[64];
  u16 count = 0;
  u16 repeat_at = 0xFFFF, repeat_count = 0;
  bool repeat_fit = false;
};

bool parse_track_list(Str s, TrackListB* out, u32 depth = 0) {
  constexpr u32 kMaxTrackRepeatDepth = 4;
  if (depth >= kMaxTrackRepeatDepth) return false;
  Str parts[64];
  u32 n = segment(trim(s), ' ', parts, 64);
  if (n > 64) return false;
  for (u32 i = 0; i < n; i++) {
    Str p = trim(parts[i]);
    if (p.empty()) continue;
    if (p[0] == '[') continue;  // line names
    if (starts_with(p, "repeat(") && p[p.len() - 1] == ')') {
      Str args[2];
      if (segment(sub(p, 7, p.len() - 8), ',', args, 2) != 2) return false;
      Str count = trim(args[0]);
      TrackListB inner;
      if (!parse_track_list(args[1], &inner, depth + 1) || inner.repeat_at != 0xFFFF) return false;
      if (count == "auto-fill" || count == "auto-fit") {
        if (out->repeat_at != 0xFFFF) return false;
        out->repeat_at = out->count;
        out->repeat_count = inner.count;
        out->repeat_fit = count == "auto-fit";
        for (u16 k = 0; k < inner.count; k++) {
          if (out->count >= 64) return false;
          out->tracks[out->count++] = inner.tracks[k];
        }
        continue;
      }
      f64 times;
      if (!parse_number(count, &times) || !(times >= 1 && times <= 64)) return false;
      for (u32 t = 0; t < (u32)times; t++)
        for (u16 k = 0; k < inner.count; k++) {
          if (out->count >= 64) return false;
          out->tracks[out->count++] = inner.tracks[k];
        }
      continue;
    }
    if (out->count >= 64) return false;
    if (!parse_track(p, &out->tracks[out->count++])) return false;
  }
  return out->count > 0;
}

// Track lists are interned: equal lists share one TrackList (process memory: styles point to them).
const TrackList* intern_tracks(const TrackListB& b) {
  static HashMap<u64, Array<const TrackList*>> table;
  SharedAlloc shared;
  u64 h = hash_combine(hash_u64(b.count), hash_combine(b.repeat_at, b.repeat_count * 2 + b.repeat_fit));
  for (u16 i = 0; i < b.count; i++) {
    const Track& t = b.tracks[i];
    const Breadth* br[2] = {&t.min, &t.max};
    for (const Breadth* x : br) {
      u32 bits[5];
      memcpy(&bits[0], &x->fr, 4);
      memcpy(&bits[1], &x->len.px, 4);
      memcpy(&bits[2], &x->len.pct, 4);
      bits[3] = (u32)x->kind;
      bits[4] = (u32)x->len.kind;
      h = hash_combine(h, hash_bytes(bits, sizeof bits));
    }
  }
  Array<const TrackList*>& bucket = table.get_or_add(h);
  for (const TrackList* t : bucket) {
    if (t->count != b.count || t->repeat_at != b.repeat_at || t->repeat_count != b.repeat_count || t->repeat_fit != b.repeat_fit)
      continue;
    bool same = true;
    for (u16 i = 0; i < b.count && same; i++) {
      const Track &x = t->tracks[i], &y = b.tracks[i];
      same = x.min.kind == y.min.kind && x.min.fr == y.min.fr && x.min.len == y.min.len && x.max.kind == y.max.kind &&
             x.max.fr == y.max.fr && x.max.len == y.max.len;
    }
    if (same) return t;
  }
  Track* tracks = cls_new_array<Track>(b.count);
  for (u16 i = 0; i < b.count; i++) tracks[i] = b.tracks[i];
  TrackList* tl = cls_new_array<TrackList>(1);
  tl->tracks = tracks;
  tl->count = b.count;
  tl->repeat_at = b.repeat_at;
  tl->repeat_count = b.repeat_count;
  tl->repeat_fit = b.repeat_fit;
  bucket.push(tl);
  return tl;
}

// ---------------------------------------------------------------------------------------------
// tailwind-merge class groups (tailwind-merge 3.7.3 src/lib/default-config.ts). Utilities without
// a group (tw-animate-css, shadcn's custom utilities) never conflict, like in tailwind-merge.

enum Tg : u16 {
  TgNone,
  TgAspect, TgContainerType, TgColumns, TgBox, TgDisplay, TgSr, TgNotSr, TgIsolation, TgObjectFit, TgObjectPosition,
  TgOverflow, TgOverflowX, TgOverflowY, TgOverscroll, TgOverscrollX, TgOverscrollY, TgPosition,
  TgInset, TgInsetX, TgInsetY, TgStart, TgEnd, TgTop, TgRight, TgBottom, TgLeft, TgVisibility, TgZ,
  TgBasis, TgFlexDirection, TgFlexWrap, TgFlex, TgGrow, TgShrink, TgOrder,
  TgGridCols, TgColStartEnd, TgColStart, TgColEnd, TgGridRows, TgRowStartEnd, TgRowStart, TgRowEnd, TgGridFlow,
  TgAutoCols, TgAutoRows, TgGap, TgGapX, TgGapY, TgJustifyContent, TgJustifyItems, TgJustifySelf, TgAlignContent,
  TgAlignItems, TgAlignSelf, TgPlaceContent, TgPlaceItems, TgPlaceSelf,
  TgP, TgPx, TgPy, TgPs, TgPe, TgPt, TgPr, TgPb, TgPl, TgM, TgMx, TgMy, TgMs, TgMe, TgMt, TgMr, TgMb, TgMl,
  TgSpaceX, TgSpaceXReverse, TgSpaceY, TgSpaceYReverse, TgSize, TgW, TgMinW, TgMaxW, TgH, TgMinH, TgMaxH,
  TgFontSize, TgFontSmoothing, TgFontStyle, TgFontWeight, TgFontFamily, TgFvnNormal, TgFvnOrdinal,
  TgFvnSlashedZero, TgFvnFigure, TgFvnSpacing, TgFvnFraction, TgTracking, TgLineClamp, TgLeading,
  TgListStyleType, TgListStylePosition, TgTextAlignment, TgPlaceholderColor, TgTextColor, TgTextDecoration,
  TgTextDecorationStyle, TgTextDecorationThickness, TgTextDecorationColor, TgUnderlineOffset, TgTextTransform,
  TgTextOverflow, TgTruncate, TgTextWrap, TgIndent, TgVerticalAlign, TgWhitespace, TgBreak, TgWrap, TgHyphens,
  TgContent, TgBgColor, TgBgImage, TgBgClip, TgBgSize, TgBgPosition, TgBgRepeat, TgBgAttachment, TgBgOrigin,
  TgRounded, TgRoundedS, TgRoundedE, TgRoundedT, TgRoundedR, TgRoundedB, TgRoundedL, TgRoundedSs, TgRoundedSe,
  TgRoundedEe, TgRoundedEs, TgRoundedTl, TgRoundedTr, TgRoundedBr, TgRoundedBl,
  TgBorderW, TgBorderWX, TgBorderWY, TgBorderWS, TgBorderWE, TgBorderWT, TgBorderWR, TgBorderWB, TgBorderWL,
  TgDivideX, TgDivideXReverse, TgDivideY, TgDivideYReverse, TgBorderStyle, TgDivideStyle,
  TgBorderColor, TgBorderColorX, TgBorderColorY, TgBorderColorS, TgBorderColorE, TgBorderColorT, TgBorderColorR,
  TgBorderColorB, TgBorderColorL, TgDivideColor, TgOutlineStyle, TgOutlineOffset, TgOutlineW, TgOutlineColor,
  TgShadow, TgShadowColor, TgInsetShadow, TgInsetShadowColor, TgRingW, TgRingWInset, TgRingColor, TgRingOffsetW,
  TgRingOffsetColor, TgInsetRingW, TgInsetRingColor, TgOpacity, TgMixBlend, TgFilter, TgBlur, TgDropShadow,
  TgBackdropFilter, TgBackdropBlur, TgBorderCollapse, TgCaption, TgTransition, TgDuration, TgEase, TgDelay,
  TgAnimate, TgRotate, TgScale, TgScaleX, TgScaleY, TgSkew, TgSkewX, TgSkewY, TgTransform, TgTransformOrigin,
  TgTranslate, TgTranslateX, TgTranslateY, TgTranslateNone, TgAccent, TgAppearance, TgCaretColor, TgCursor,
  TgFieldSizing, TgPointerEvents, TgResize, TgScrollBehavior, TgScrollM, TgScrollP, TgSnapAlign, TgSnapType,
  TgSnapStrictness, TgTouch, TgSelect, TgWillChange, TgFill, TgStrokeW, TgStroke, TgContain, TgScrollFade,
  // Scrollbars: scrollbar-width, -color (thumb, track) and -gutter, then this library's.
  TgScrollbarWidth, TgScrollbarThumb, TgScrollbarTrack, TgScrollbarGutter, TgScrollbarHideX, TgScrollbarHideY,
  TgScrollbarSize, TgScrollbarW, TgScrollbarH, TgScrollbarCorner, TgScrollbarThumbRounded, TgScrollbarTrackRounded,
  TgScrollbarP, TgScrollbarPx, TgScrollbarPy, TgScrollbarPt, TgScrollbarPr, TgScrollbarPb, TgScrollbarPl,
  TgScrollbarM, TgScrollbarMx, TgScrollbarMy, TgScrollbarMt, TgScrollbarMr, TgScrollbarMb, TgScrollbarMl,
  TgScrollbarThumbMin, TgScrollbarShow, TgScrollbarDuration, TgScrollbarDelay,
  TgGradientFrom, TgGradientVia, TgGradientTo, TgGradientFromPos, TgGradientViaPos, TgGradientToPos,
  TgTableLayout, TgBorderSpacing, TgBorderSpacingX, TgBorderSpacingY,
  // This library's: text-box-trim-* and text-box-edge-*.
  TgTextBoxTrim, TgTextBoxEdge,
  TgCount,
};
// Groups >= this are arbitrary properties ([--x:...]): the custom property id or property order.
constexpr u16 kTgArbitrary = 0x8000;

struct Conflict {
  Tg group;
  Tg removes[16];
};
// conflictingClassGroups: a later class of `group` removes earlier classes of these groups.
constexpr Conflict kConflicts[] = {
    {TgOverflow, {TgOverflowX, TgOverflowY}},
    {TgOverscroll, {TgOverscrollX, TgOverscrollY}},
    {TgInset, {TgInsetX, TgInsetY, TgStart, TgEnd, TgTop, TgRight, TgBottom, TgLeft}},
    {TgInsetX, {TgStart, TgEnd, TgRight, TgLeft}},
    {TgInsetY, {TgTop, TgBottom}},
    {TgFlex, {TgBasis, TgGrow, TgShrink}},
    {TgGap, {TgGapX, TgGapY}},
    {TgBorderSpacing, {TgBorderSpacingX, TgBorderSpacingY}},
    {TgPlaceContent, {TgAlignContent, TgJustifyContent}},
    {TgPlaceItems, {TgAlignItems, TgJustifyItems}},
    {TgPlaceSelf, {TgAlignSelf, TgJustifySelf}},
    {TgP, {TgPx, TgPy, TgPs, TgPe, TgPt, TgPr, TgPb, TgPl}},
    {TgPx, {TgPs, TgPe, TgPr, TgPl}},
    {TgPy, {TgPt, TgPb}},
    {TgM, {TgMx, TgMy, TgMs, TgMe, TgMt, TgMr, TgMb, TgMl}},
    {TgMx, {TgMs, TgMe, TgMr, TgMl}},
    {TgMy, {TgMt, TgMb}},
    {TgSize, {TgW, TgH}},
    {TgFontSize, {TgLeading}},
    {TgFvnNormal, {TgFvnOrdinal, TgFvnSlashedZero, TgFvnFigure, TgFvnSpacing, TgFvnFraction}},
    {TgFvnOrdinal, {TgFvnNormal}},
    {TgFvnSlashedZero, {TgFvnNormal}},
    {TgFvnFigure, {TgFvnNormal}},
    {TgFvnSpacing, {TgFvnNormal}},
    {TgFvnFraction, {TgFvnNormal}},
    {TgLineClamp, {TgDisplay, TgOverflow}},
    {TgTruncate, {TgTextOverflow, TgOverflow, TgOverflowX, TgOverflowY, TgWhitespace}},
    {TgSr, {TgNotSr, TgPosition, TgSize, TgW, TgH, TgP, TgPx, TgPy, TgPs, TgPe, TgPt, TgPr, TgPb, TgPl, TgM}},
    {TgSr, {TgMx, TgMy, TgMs, TgMe, TgMt, TgMr, TgMb, TgMl, TgOverflow, TgOverflowX, TgOverflowY, TgWhitespace}},
    {TgNotSr, {TgSr}},
    {TgRounded, {TgRoundedS, TgRoundedE, TgRoundedT, TgRoundedR, TgRoundedB, TgRoundedL, TgRoundedSs, TgRoundedSe,
                 TgRoundedEe, TgRoundedEs, TgRoundedTl, TgRoundedTr, TgRoundedBr, TgRoundedBl}},
    {TgRoundedS, {TgRoundedSs, TgRoundedEs}},
    {TgRoundedE, {TgRoundedSe, TgRoundedEe}},
    {TgRoundedT, {TgRoundedTl, TgRoundedTr}},
    {TgRoundedR, {TgRoundedTr, TgRoundedBr}},
    {TgRoundedB, {TgRoundedBr, TgRoundedBl}},
    {TgRoundedL, {TgRoundedTl, TgRoundedBl}},
    {TgBorderW, {TgBorderWX, TgBorderWY, TgBorderWS, TgBorderWE, TgBorderWT, TgBorderWR, TgBorderWB, TgBorderWL}},
    {TgBorderWX, {TgBorderWS, TgBorderWE, TgBorderWR, TgBorderWL}},
    {TgBorderWY, {TgBorderWT, TgBorderWB}},
    {TgBorderColor, {TgBorderColorX, TgBorderColorY, TgBorderColorS, TgBorderColorE, TgBorderColorT, TgBorderColorR,
                     TgBorderColorB, TgBorderColorL}},
    {TgBorderColorX, {TgBorderColorS, TgBorderColorE, TgBorderColorR, TgBorderColorL}},
    {TgBorderColorY, {TgBorderColorT, TgBorderColorB}},
    {TgTranslate, {TgTranslateX, TgTranslateY, TgTranslateNone}},
    {TgTranslateNone, {TgTranslate, TgTranslateX, TgTranslateY}},
    {TgTranslateX, {TgTranslateNone}},
    {TgTranslateY, {TgTranslateNone}},
    {TgScrollM, {}},
    {TgTouch, {}},
    {TgScrollbarSize, {TgScrollbarW, TgScrollbarH}},
    {TgScrollbarP, {TgScrollbarPx, TgScrollbarPy, TgScrollbarPt, TgScrollbarPr, TgScrollbarPb, TgScrollbarPl}},
    {TgScrollbarPx, {TgScrollbarPr, TgScrollbarPl}},
    {TgScrollbarPy, {TgScrollbarPt, TgScrollbarPb}},
    {TgScrollbarM, {TgScrollbarMx, TgScrollbarMy, TgScrollbarMt, TgScrollbarMr, TgScrollbarMb, TgScrollbarMl}},
    {TgScrollbarMx, {TgScrollbarMr, TgScrollbarMl}},
    {TgScrollbarMy, {TgScrollbarMt, TgScrollbarMb}},
};

// ---------------------------------------------------------------------------------------------
// Class tokens

// A class token: variants, then the utility. "hover:!bg-red-500/50" has the variant "hover", the
// important flag, the root "bg", the value "red-500" and the modifier "50".
struct Cand {
  Str raw;          // the whole token
  union {
    Str variants[24];  // variant_count used (uninitialized storage: Cands are made per token)
  };
  u32 variant_count = 0;
  Str base;         // the utility without variants and important marks
  bool important = false;
  bool negative = false;  // "-mt-2"
  Str root, value;        // value: named ("red-500", "4") or empty
  bool arbitrary = false; // value was [...] or (--x)
  Str arb;                // the decoded arbitrary value (type hint removed)
  Str hint;               // the type hint of [hint:...] / (hint:--x)
  Str modifier;           // after '/': named, [arbitrary] or (--x)
  Str fraction;           // "1/2" when value and modifier are integers
  Cand() {}
};

// Output of one utility.
struct Out {
  union {
    Decl decls[24];  // n used (uninitialized storage: an Out is made per token)
  };
  u32 n = 0;
  u16 order[16];  // stylesheet order of the declared properties (sorted later)
  u32 norder = 0;
  u32 count = 0;  // the compiler's declaration count (custom properties included)
  u16 group = TgNone;
  bool ignored = false;       // accepted, no effect on Style
  bool child_target = false;  // :where(& > :not(:last-child)) (space-*, divide-*)
  bool container = false;
  Str container_name;
  Out() {}

  Decl& add(Prop p, DeclKind k) {
    IW_CHECK(n < IW_COUNT(decls));
    Decl& d = *IW_NEW(&decls[n++]) Decl();
    d.prop = p;
    d.kind = k;
    return d;
  }
  Decl& kw(Prop p, u8 v) {
    Decl& d = add(p, DeclKind::Keyword);
    d.kw = v;
    return d;
  }
  Decl& num(Prop p, f32 v) {
    Decl& d = add(p, DeclKind::Number);
    d.num = v;
    return d;
  }
  void len(Prop p, const LenVal& v) {
    if (v.expr) {
      add(p, DeclKind::Expr).expr = v.expr;
    } else {
      Decl& d = add(p, DeclKind::Length);
      d.len = v.len;
      d.kw = (u8)v.kind;
    }
  }
  Decl& px(Prop p, f32 v) {
    Decl& d = add(p, DeclKind::Length);
    d.len.px = v;
    d.kw = (u8)LenKind::Fixed;
    return d;
  }
  Decl& color(Prop p, const ColorVal& c) {
    Decl& d = add(p, DeclKind::Color);
    d.color = c;
    return d;
  }
  void sort(u16 po_index) {
    if (norder < IW_COUNT(order)) order[norder++] = po_index;
  }
  void sorts(u16 a, u16 b) {
    sort(a);
    sort(b);
  }
  // Marks the declarations from `from` on as logical (DeclInline).
  void logical(u32 from) {
    for (u32 i = from; i < n; i++) decls[i].flags |= DeclInline;
  }
};

// Applies a 0..1 alpha to every color of a decl list (opacity modifiers on composite values).
ColorVal with_alpha(ColorVal c, f32 a) {
  c.alpha *= a;
  return c;
}

bool parse_cand_value(Str v, Cand* c) {
  // Arbitrary value: "[...]" with an optional "hint:" prefix, or "(--x)" / "(hint:--x)".
  if (v.len() >= 2 && v[0] == '[' && v[v.len() - 1] == ']') {
    Str inner = sub(v, 1, v.len() - 2);
    if (inner.empty()) return false;
    Str decoded = decode_arbitrary(inner);
    for (usize i = 0; i < decoded.len(); i++) {
      char ch = decoded[i];
      if (ch == ':') {
        c->hint = sub(decoded, 0, i);
        decoded = sub(decoded, i + 1);
        break;
      }
      if (ch != '-' && !(ch >= 'a' && ch <= 'z')) break;
    }
    if (trim(decoded).empty()) return false;
    c->arbitrary = true;
    c->arb = decoded;
    return true;
  }
  if (v.len() >= 2 && v[0] == '(' && v[v.len() - 1] == ')') {
    Str inner = sub(v, 1, v.len() - 2);
    Str parts[2];
    if (segment(inner, ':', parts, 2) == 2) {
      c->hint = parts[0];
      inner = parts[1];
    }
    if (!starts_with(inner, "--")) return false;
    String s;
    s.append("var(");
    s.append(inner);
    s.append(")");
    char* p = arena_array<char>(scratch(), s.len());
    memcpy(p, s.c_str(), s.len());
    c->arbitrary = true;
    c->arb = Str(p, s.len());
    return true;
  }
  if (find(v, '[') >= 0 || find(v, '(') >= 0) return false;
  c->value = v;
  return true;
}

// ---------------------------------------------------------------------------------------------
// Value helpers for utilities

constexpr u32 kAllowFraction = 1, kAllowNegative = 2, kAllowContainer = 4, kAllowFull = 8, kAllowPx = 16;

LenVal negate(LenVal v) {
  if (v.expr) {
    Expr* e = cls_new_array<Expr>(1);
    e->op = ExprOp::Mul;
    Expr* m = cls_new_array<Expr>(1);
    m->op = ExprOp::Const;
    m->number = true;
    m->len.px = -1;
    e->a = m;
    e->b = v.expr;
    v.expr = e;
  } else {
    v.len = lin_scale(v.len, -1);
  }
  return v;
}

bool arbitrary_length(const Cand& c, LenVal* out, bool allow_number = false) {
  if (!parse_length(c.arb, out, allow_number)) return false;
  if (c.negative) *out = negate(*out);
  return true;
}

// spacingUtility: --spacing(n) bare multiples of 0.25, px, fractions, theme containers, arbitrary.
bool spacing_value(const Cand& c, u32 flags, LenVal* out) {
  *out = {};
  if (c.negative && !(flags & kAllowNegative)) return false;
  if (c.arbitrary) {
    if (!c.modifier.empty()) return false;
    return arbitrary_length(c, out);
  }
  if (c.value.empty()) return false;
  f64 v;
  if (!c.fraction.empty()) {
    if (!(flags & kAllowFraction)) return false;
    Str parts[2];
    segment(c.fraction, '/', parts, 2);
    if (!is_positive_integer(parts[0]) || !is_positive_integer(parts[1])) return false;
    f64 a, b;
    parse_number(parts[0], &a);
    parse_number(parts[1], &b);
    if (b == 0) return false;
    out->len = lin_pct((f32)(a / b * 100));
  } else if (!c.modifier.empty()) {
    return false;
  } else if (c.value == "px") {
    if (!(flags & kAllowPx)) return false;
    out->len.px = 1;
  } else if (c.value == "full" && (flags & kAllowFull)) {
    out->len.pct = 100;
  } else if ((flags & kAllowContainer) && theme_container(c.value, (f32*)&out->len.px)) {
  } else if (is_quarter_multiple(c.value, &v)) {
    out->len.px = (f32)(v * kSpacingPx);
  } else {
    return false;
  }
  if (c.negative) out->len = lin_scale(out->len, -1);
  return true;
}

// A color utility value: theme palette, inkwell ui tokens, current/transparent/inherit, arbitrary,
// with the opacity modifier applied.
bool color_value(const Cand& c, ColorVal* out) {
  if (c.negative) return false;
  if (c.arbitrary) {
    if (!c.hint.empty() && c.hint != "color") return false;
    if (!parse_color_value(c.arb, out)) return false;
  } else {
    if (c.value.empty()) return false;
    Color fixed;
    if (c.value == "current") {
      *out = {};
      out->kind = ColorKind::Current;
    } else if (c.value == "transparent") {
      *out = color_fixed({0, 0, 0, 0});
    } else if (c.value == "inherit") {
      *out = {};
      out->kind = ColorKind::Inherit;
    } else if (theme_palette(c.value, &fixed)) {
      *out = color_fixed(fixed);
      f32 lab[3];
      if (parse_color_oklab(theme_palette_source(c.value), lab)) out->var = color_exact_id(lab);
    } else {
      ArenaScope scope(scratch());
      String name;
      name.append("--color-");
      name.append(c.value);
      Str css = theme_variable(name.str());
      if (css.empty() || !parse_color_value(css, out)) return false;
    }
  }
  if (!c.modifier.empty() && !apply_alpha_modifier(c.modifier, out)) return false;
  return true;
}

bool hint_is(const Cand& c, Str a, Str b = {}, Str d = {}) {
  return c.hint.empty() || c.hint == a || (!b.empty() && c.hint == b) || (!d.empty() && c.hint == d);
}

// the compiler's inferDataType for the arbitrary values of overloaded utilities (color vs length...).
bool looks_like_color(Str v) {
  v = trim(v);
  if (starts_with(v, "var(")) return false;
  ColorVal c;
  return parse_color_value(v, &c);
}

bool looks_like_length(Str v) {
  v = trim(v);
  if (starts_with(v, "var(")) return false;
  if (starts_with(v, "calc(") || starts_with(v, "min(") || starts_with(v, "max(") || starts_with(v, "clamp(") ||
      starts_with(v, "--spacing("))
    return true;
  Num n;
  if (!parse_num(v, &n) || n.unit.empty() || n.unit == "%") return false;
  LinLen l;
  return unit_len(n.v, n.unit, &l);
}

bool looks_like_percentage(Str v) {
  Num n;
  return parse_num(trim(v), &n) && n.unit == "%";
}

bool looks_like_number(Str v) {
  f64 x;
  return parse_number(v, &x) || starts_with(trim(v), "calc(");
}

// Integer value (bare positive integer or arbitrary number), optionally negative.
bool int_value(const Cand& c, i32* out) {
  f64 v;
  if (c.arbitrary) {
    if (!parse_number(c.arb, &v)) return false;
  } else {
    if (!is_positive_integer(c.value) || !c.modifier.empty()) return false;
    parse_number(c.value, &v);
  }
  *out = clamp_i32(c.negative ? -v : v);
  return true;
}

// Time in ms: bare integers are ms, arbitrary values take ms or s.
bool time_value(const Cand& c, f32* ms) {
  if (c.arbitrary) {
    Num n;
    if (!parse_num(trim(c.arb), &n)) return false;
    if (n.unit == "ms") *ms = (f32)n.v;
    else if (n.unit == "s") *ms = (f32)(n.v * 1000);
    else return false;
    return true;
  }
  if (!is_positive_integer(c.value) || !c.modifier.empty()) return false;
  f64 v;
  parse_number(c.value, &v);
  *ms = (f32)v;
  return true;
}

bool parse_easing(Str v, Easing* out) {
  v = trim(v);
  if (v == "linear") return (*out = kEaseLinear), true;
  if (v == "ease") return (*out = kEaseCss), true;
  if (v == "ease-in") return (*out = {0.42f, 0, 1, 1}), true;
  if (v == "ease-out") return (*out = {0, 0, 0.58f, 1}), true;
  if (v == "ease-in-out") return (*out = {0.42f, 0, 0.58f, 1}), true;
  if (starts_with(v, "cubic-bezier(") && v[v.len() - 1] == ')') {
    Str p[4];
    if (segment(sub(v, 13, v.len() - 14), ',', p, 4) != 4) return false;
    f64 x[4];
    for (u32 i = 0; i < 4; i++)
      if (!parse_number(p[i], &x[i])) return false;
    *out = {(f32)x[0], (f32)x[1], (f32)x[2], (f32)x[3]};
    return true;
  }
  return false;
}

// A CSS <angle> in degrees (deg, rad, turn, grad, or a bare 0).
bool parse_angle(Str s, f64* deg) {
  Num n;
  if (!parse_num(trim(s), &n)) return false;
  if (n.unit == "deg") *deg = n.v;
  else if (n.unit == "rad") *deg = n.v * (180 / 3.14159265358979323846);
  else if (n.unit == "turn") *deg = n.v * 360;
  else if (n.unit == "grad") *deg = n.v * 0.9;
  else if (n.unit.empty() && n.v == 0) *deg = 0;
  else return false;
  return true;
}

// Angle in degrees: bare integers, arbitrary deg/rad/turn/grad.
bool angle_value(const Cand& c, f32* deg) {
  f64 v;
  if (c.arbitrary) {
    if (!parse_angle(c.arb, &v)) return false;
  } else {
    if (!is_positive_integer(c.value) || !c.modifier.empty()) return false;
    parse_number(c.value, &v);
  }
  *deg = (f32)(c.negative ? -v : v);
  return true;
}

// Scale factor: bare integers are percentages (scale-95 = 0.95), arbitrary numbers or percentages.
bool percent_factor(const Cand& c, f32* out, bool bare_percent = true) {
  f64 v;
  if (c.arbitrary) {
    Num n;
    if (!parse_num(trim(c.arb), &n)) return false;
    if (n.unit == "%") v = n.v / 100;
    else if (n.unit.empty()) v = n.v;
    else return false;
  } else {
    if (!is_positive_integer(c.value) || !c.modifier.empty()) return false;
    parse_number(c.value, &v);
    if (bare_percent) v /= 100;
  }
  *out = (f32)(c.negative ? -v : v);
  return true;
}

// A theme radius: calc(var(--radius) * factor) per the component's @theme inline, or a fixed value.
LenVal radius_value(f32 px, f32 factor) {
  LenVal v;
  if (factor <= 0) {
    v.len.px = px;
    return v;
  }
  Expr* var = cls_new_array<Expr>(1);
  var->op = ExprOp::Var;
  var->var = var_id("--radius");
  if (factor == 1) {
    v.expr = var;
    return v;
  }
  Expr* k = cls_new_array<Expr>(1);
  k->op = ExprOp::Const;
  k->number = true;
  k->len.px = factor;
  Expr* m = cls_new_array<Expr>(1);
  m->op = ExprOp::Mul;
  m->a = var;
  m->b = k;
  v.expr = m;
  return v;
}

// Layer list of a theme shadow with the alpha modifier applied (shadow-md/50).
ShadowValue theme_shadow_value(const ThemeShadow* src, u32 count, f32 alpha, bool has_alpha) {
  ShadowLayer layers[4];
  for (u32 i = 0; i < count; i++) {
    ShadowLayer& l = layers[i];
    l = ShadowLayer();
    l.x = src[i].x, l.y = src[i].y, l.blur = src[i].blur, l.spread = src[i].spread;
    l.inset = src[i].inset;
    l.color = color_fixed(src[i].color);
    if (has_alpha) l.color.fixed.a = (u8)(alpha * 255 + 0.5f);
    l.replaceable = true;
  }
  return {cls_copy(layers, count), (u16)count};
}

// Easing written by ease-* (theme keys, linear, initial, arbitrary).
bool ease_value(const Cand& c, Easing* out) {
  if (c.arbitrary) return parse_easing(c.arb, out);
  if (!c.modifier.empty()) return false;
  if (c.value == "initial") return (*out = kEaseCss), true;
  return theme_ease(c.value, out);
}

// var(--name) or var(--name, fallback) as a whole value.
bool var_ref(Str v, u16* id, Str* fallback) {
  v = trim(v);
  if (!starts_with(v, "var(") || v[v.len() - 1] != ')') return false;
  Str inner = sub(v, 4, v.len() - 5);
  isize comma = find(inner, ',');
  Str name = trim(comma < 0 ? inner : sub(inner, 0, (usize)comma));
  if (!starts_with(name, "--") || name.len() < 3) return false;
  *id = var_id(name);
  *fallback = comma < 0 ? Str() : cls_str(trim(sub(inner, (usize)comma + 1)));
  return true;
}

// A value of a variable for properties the cascade parses at use (times, easings).
bool css_var_value(const Cand& c, u16* id, Str* fallback) {
  return c.arbitrary && c.modifier.empty() && var_ref(c.arb, id, fallback);
}
void css_var_decl(Out& o, Prop p, u16 id, Str fallback) {
  Decl& d = o.add(p, DeclKind::CssVar);
  d.var = id;
  d.text = fallback;
}

// The var() form of a numeric or length utility ((--x), [var(--x)], (length:--x)): an expression
// the cascade evaluates.
const Expr* var_value(const Cand& c) {
  if (!c.arbitrary || c.negative || !c.modifier.empty()) return nullptr;
  Str v = trim(c.arb);
  if (!starts_with(v, "var(")) return nullptr;
  LenVal lv;
  return parse_length(v, &lv) ? lv.expr : nullptr;
}
void num_or_expr(Out& o, Prop p, f32 v, const Expr* e) {
  if (e) o.add(p, DeclKind::Expr).expr = e;
  else o.num(p, v);
}

// the compiler's linear gradient directions (bg-linear-to-*, bg-gradient-to-*).
struct LinearDirection {
  const char* name;
  const char* css;
};
constexpr LinearDirection kLinearDirections[] = {
    {"to-t", "to top"},       {"to-tr", "to top right"}, {"to-r", "to right"}, {"to-br", "to bottom right"},
    {"to-b", "to bottom"},    {"to-bl", "to bottom left"}, {"to-l", "to left"}, {"to-tl", "to top left"},
};

// ---------------------------------------------------------------------------------------------
// Static utilities (exact names). Built once into a hash map: name -> entry.

struct StaticEntry {
  Decl decls[4];
  u8 n = 0;
  u16 order[4];
  u8 norder = 0;
  u8 count = 0;
  u16 group = TgNone;
  bool ignored = false;
  u8 special = 0;  // nonzero: handled in code (special_static)
};

enum : u8 { SpNone, SpSrOnly, SpNotSrOnly, SpTruncate, SpFlex1Like };

struct StaticTable {
  HashMap<Str, u32> index;
  Array<StaticEntry> entries;
};

struct StaticBuilder {
  StaticTable* t;
  StaticEntry* e = nullptr;

  StaticBuilder& u(Str name, u16 group, u8 count = 1) {
    t->index.set(name, t->entries.len);
    e = &t->entries.push(StaticEntry());
    e->group = group;
    e->count = count;
    return *this;
  }
  StaticBuilder& sort(u16 o) {
    if (e->norder < 4) e->order[e->norder++] = o;
    return *this;
  }
  Decl& add(Prop p, DeclKind k) {
    IW_CHECK(e->n < 4);
    Decl& d = e->decls[e->n++];
    d = Decl();
    d.prop = p;
    d.kind = k;
    return d;
  }
  StaticBuilder& kw(Prop p, u8 v) {
    add(p, DeclKind::Keyword).kw = v;
    return *this;
  }
  StaticBuilder& num(Prop p, f32 v) {
    add(p, DeclKind::Number).num = v;
    return *this;
  }
  StaticBuilder& lenk(Prop p, LenKind k, f32 px = 0, f32 pct = 0, f32 vw = 0, f32 vh = 0) {
    Decl& d = add(p, DeclKind::Length);
    d.kw = (u8)k;
    d.len.px = px;
    d.len.pct = pct;
    d.len.vw = vw;
    d.len.vh = vh;
    return *this;
  }
  StaticBuilder& ignore() {
    e->ignored = true;
    return *this;
  }
  StaticBuilder& special(u8 s) {
    e->special = s;
    return *this;
  }
};

void build_static(StaticTable& t) {
  StaticBuilder b{&t};
  // display
  struct {
    const char* name;
    Display d;
  } displays[] = {
      {"block", Display::Block}, {"inline-block", Display::InlineBlock}, {"inline", Display::Inline},
      {"hidden", Display::None}, {"inline-flex", Display::InlineFlex}, {"table", Display::Table},
      {"inline-table", Display::InlineTable}, {"table-caption", Display::TableCaption}, {"table-cell", Display::TableCell},
      {"table-column", Display::TableColumn}, {"table-column-group", Display::TableColumnGroup}, {"table-footer-group", Display::TableFooterGroup},
      {"table-header-group", Display::TableHeaderGroup}, {"table-row-group", Display::TableRowGroup}, {"table-row", Display::TableRow},
      {"flow-root", Display::Block}, {"flex", Display::Flex}, {"grid", Display::Grid},
      {"inline-grid", Display::InlineGrid}, {"contents", Display::Contents},
  };
  for (auto& d : displays) b.u(cstr(d.name), TgDisplay).sort(po("display")).kw(Prop::Display, (u8)d.d);
  b.u("list-item", TgDisplay).sort(po("display")).kw(Prop::Display, (u8)Display::Block | KwListItem);
  // list-style-type and list-style-position (list-image-* stays ignored)
  b.u("list-none", TgListStyleType).sort(po("list-style-type")).kw(Prop::ListStyleType, (u8)ListStyleType::None);
  b.u("list-disc", TgListStyleType).sort(po("list-style-type")).kw(Prop::ListStyleType, (u8)ListStyleType::Disc);
  b.u("list-decimal", TgListStyleType).sort(po("list-style-type")).kw(Prop::ListStyleType, (u8)ListStyleType::Decimal);
  b.u("list-inside", TgListStylePosition).sort(po("list-style-position")).kw(Prop::ListStylePosition, 1);
  b.u("list-outside", TgListStylePosition).sort(po("list-style-position")).kw(Prop::ListStylePosition, 0);
  // vertical-align, table-layout, caption-side, border-collapse
  struct {
    const char* name;
    VerticalAlign v;
  } valigns[] = {{"align-baseline", VerticalAlign::Baseline},     {"align-top", VerticalAlign::Top},
                 {"align-middle", VerticalAlign::Middle},         {"align-bottom", VerticalAlign::Bottom},
                 {"align-text-top", VerticalAlign::TextTop},      {"align-text-bottom", VerticalAlign::TextBottom},
                 {"align-sub", VerticalAlign::Sub},               {"align-super", VerticalAlign::Super}};
  for (auto& v : valigns) b.u(cstr(v.name), TgVerticalAlign).sort(po("vertical-align")).kw(Prop::VerticalAlign, (u8)v.v);
  b.u("table-auto", TgTableLayout).sort(po("table-layout")).kw(Prop::TableLayout, 0);
  b.u("table-fixed", TgTableLayout).sort(po("table-layout")).kw(Prop::TableLayout, 1);
  b.u("caption-top", TgCaption).sort(po("caption-side")).kw(Prop::CaptionSide, 0);
  b.u("caption-bottom", TgCaption).sort(po("caption-side")).kw(Prop::CaptionSide, 1);
  b.u("border-collapse", TgBorderCollapse).sort(po("border-collapse")).kw(Prop::BorderCollapse, 1);
  b.u("border-separate", TgBorderCollapse).sort(po("border-collapse")).kw(Prop::BorderCollapse, 0);
  b.u("sr-only", TgSr, 9).special(SpSrOnly);
  b.u("not-sr-only", TgNotSr, 8).special(SpNotSrOnly);
  b.u("truncate", TgTruncate, 3).special(SpTruncate);
  // position, visibility, isolation, box-sizing
  b.u("static", TgPosition).sort(po("position")).kw(Prop::Position, (u8)Position::Static);
  b.u("fixed", TgPosition).sort(po("position")).kw(Prop::Position, (u8)Position::Fixed);
  b.u("absolute", TgPosition).sort(po("position")).kw(Prop::Position, (u8)Position::Absolute);
  b.u("relative", TgPosition).sort(po("position")).kw(Prop::Position, (u8)Position::Relative);
  b.u("sticky", TgPosition).sort(po("position")).kw(Prop::Position, (u8)Position::Sticky);
  b.u("visible", TgVisibility).sort(po("visibility")).kw(Prop::Visibility, (u8)Visibility::Visible);
  b.u("invisible", TgVisibility).sort(po("visibility")).kw(Prop::Visibility, (u8)Visibility::Hidden);
  b.u("collapse", TgVisibility).sort(po("visibility")).kw(Prop::Visibility, (u8)Visibility::Collapse);
  b.u("isolate", TgIsolation).sort(po("isolation")).kw(Prop::Isolation, 1);
  b.u("isolation-auto", TgIsolation).sort(po("isolation")).kw(Prop::Isolation, 0);
  b.u("box-border", TgBox).sort(po("box-sizing")).kw(Prop::BoxSizing, (u8)BoxSizing::BorderBox);
  b.u("box-content", TgBox).sort(po("box-sizing")).kw(Prop::BoxSizing, (u8)BoxSizing::ContentBox);
  // overflow
  struct {
    const char* name;
    Overflow o;
  } overflows[] = {{"auto", Overflow::Auto}, {"hidden", Overflow::Hidden}, {"clip", Overflow::Clip},
                   {"visible", Overflow::Visible}, {"scroll", Overflow::Scroll}};
  for (auto& o : overflows) {
    ArenaScope scope(scratch());
    String n1, n2, n3;
    n1.appendf("overflow-%s", o.name);
    n2.appendf("overflow-x-%s", o.name);
    n3.appendf("overflow-y-%s", o.name);
    b.u(cls_str(n1.str()), TgOverflow).sort(po("overflow")).kw(Prop::OverflowX, (u8)o.o).kw(Prop::OverflowY, (u8)o.o);
    b.u(cls_str(n2.str()), TgOverflowX).sort(po("overflow-x")).kw(Prop::OverflowX, (u8)o.o);
    b.u(cls_str(n3.str()), TgOverflowY).sort(po("overflow-y")).kw(Prop::OverflowY, (u8)o.o);
  }
  constexpr u8 top = 1 << SideTop, right = 1 << SideRight, bottom = 1 << SideBottom, left = 1 << SideLeft;
  const struct { const char* name; u8 edges; } fade_modes[] = {
      {"scroll-fade", top | right | bottom | left}, {"scroll-fade-x", left | right}, {"scroll-fade-y", top | bottom},
      {"scroll-fade-t", top}, {"scroll-fade-r", right}, {"scroll-fade-b", bottom}, {"scroll-fade-l", left},
      {"scroll-fade-s", kFadeStart}, {"scroll-fade-e", kFadeEnd}, {"scroll-fade-none", 0},
  };
  for (auto mode : fade_modes)
    b.u(cstr(mode.name), TgScrollFade).sort(po("mask-image")).kw(Prop::ScrollFade, mode.edges);
  // pointer events, user select, field sizing, appearance
  b.u("pointer-events-none", TgPointerEvents).sort(po("pointer-events")).kw(Prop::PointerEvents, (u8)PointerEvents::None);
  b.u("pointer-events-auto", TgPointerEvents).sort(po("pointer-events")).kw(Prop::PointerEvents, (u8)PointerEvents::Auto);
  b.u("select-none", TgSelect, 2).kw(Prop::UserSelect, (u8)UserSelect::None);
  b.u("select-text", TgSelect, 2).kw(Prop::UserSelect, (u8)UserSelect::Text);
  b.u("select-all", TgSelect, 2).kw(Prop::UserSelect, (u8)UserSelect::All);
  b.u("select-auto", TgSelect, 2).kw(Prop::UserSelect, (u8)UserSelect::Auto);
  // touch-action (touch-pan-left and -right, -up and -down: panning along their axis)
  const struct { Str name; TouchAction t; } touches[] = {
      {"touch-auto", TouchAction::Auto},       {"touch-manipulation", TouchAction::Auto},
      {"touch-none", TouchAction::None},       {"touch-pan-x", TouchAction::PanX},
      {"touch-pan-left", TouchAction::PanX},   {"touch-pan-right", TouchAction::PanX},
      {"touch-pan-y", TouchAction::PanY},      {"touch-pan-up", TouchAction::PanY},
      {"touch-pan-down", TouchAction::PanY},
  };
  for (auto& t : touches) b.u(t.name, TgTouch).sort(po("touch-action")).kw(Prop::TouchAction, (u8)t.t);
  b.u("field-sizing-content", TgFieldSizing).sort(po("field-sizing")).kw(Prop::FieldSizing, 1);
  b.u("field-sizing-fixed", TgFieldSizing).sort(po("field-sizing")).kw(Prop::FieldSizing, 0);
  // flex
  b.u("flex-row", TgFlexDirection).sort(po("flex-direction")).kw(Prop::FlexDirection, (u8)FlexDirection::Row);
  b.u("flex-row-reverse", TgFlexDirection).sort(po("flex-direction")).kw(Prop::FlexDirection, (u8)FlexDirection::RowReverse);
  b.u("flex-col", TgFlexDirection).sort(po("flex-direction")).kw(Prop::FlexDirection, (u8)FlexDirection::Column);
  b.u("flex-col-reverse", TgFlexDirection).sort(po("flex-direction")).kw(Prop::FlexDirection, (u8)FlexDirection::ColumnReverse);
  b.u("flex-wrap", TgFlexWrap).sort(po("flex-wrap")).kw(Prop::FlexWrap, (u8)FlexWrap::Wrap);
  b.u("flex-nowrap", TgFlexWrap).sort(po("flex-wrap")).kw(Prop::FlexWrap, (u8)FlexWrap::NoWrap);
  b.u("flex-wrap-reverse", TgFlexWrap).sort(po("flex-wrap")).kw(Prop::FlexWrap, (u8)FlexWrap::WrapReverse);
  b.u("flex-auto", TgFlex).sort(po("flex")).num(Prop::FlexGrow, 1).num(Prop::FlexShrink, 1).lenk(Prop::FlexBasis, LenKind::Auto);
  b.u("flex-initial", TgFlex).sort(po("flex")).num(Prop::FlexGrow, 0).num(Prop::FlexShrink, 1).lenk(Prop::FlexBasis, LenKind::Auto);
  b.u("flex-none", TgFlex).sort(po("flex")).num(Prop::FlexGrow, 0).num(Prop::FlexShrink, 0).lenk(Prop::FlexBasis, LenKind::Auto);
  b.u("basis-auto", TgBasis).sort(po("flex-basis")).lenk(Prop::FlexBasis, LenKind::Auto);
  b.u("basis-full", TgBasis).sort(po("flex-basis")).lenk(Prop::FlexBasis, LenKind::Fixed, 0, 100);
  b.u("order-none", TgOrder).sort(po("order")).num(Prop::Order, 0);
  // alignment
  struct {
    const char* suffix;
    Align a;
  } justify[] = {{"normal", Align::Normal}, {"center", Align::Center}, {"start", Align::FlexStart},
                 {"end", Align::FlexEnd}, {"center-safe", Align::Center}, {"end-safe", Align::FlexEnd},
                 {"between", Align::SpaceBetween}, {"around", Align::SpaceAround}, {"evenly", Align::SpaceEvenly},
                 {"baseline", Align::Baseline}, {"stretch", Align::Stretch}};
  for (auto& j : justify) {
    ArenaScope scope(scratch());
    String n;
    n.appendf("justify-%s", j.suffix);
    b.u(cls_str(n.str()), TgJustifyContent).sort(po("justify-content")).kw(Prop::JustifyContent, (u8)j.a);
  }
  struct {
    const char* suffix;
    Align a;
  } items[] = {{"center", Align::Center}, {"start", Align::FlexStart}, {"end", Align::FlexEnd},
               {"center-safe", Align::Center}, {"end-safe", Align::FlexEnd}, {"baseline", Align::Baseline},
               {"baseline-last", Align::LastBaseline}, {"stretch", Align::Stretch}};
  for (auto& j : items) {
    ArenaScope scope(scratch());
    String n;
    n.appendf("items-%s", j.suffix);
    b.u(cls_str(n.str()), TgAlignItems).sort(po("align-items")).kw(Prop::AlignItems, (u8)j.a);
  }
  struct {
    const char* suffix;
    Align a;
  } contents[] = {{"normal", Align::Normal}, {"center", Align::Center}, {"start", Align::FlexStart},
                  {"end", Align::FlexEnd}, {"center-safe", Align::Center}, {"end-safe", Align::FlexEnd},
                  {"between", Align::SpaceBetween}, {"around", Align::SpaceAround}, {"evenly", Align::SpaceEvenly},
                  {"baseline", Align::Baseline}, {"stretch", Align::Stretch}};
  for (auto& j : contents) {
    ArenaScope scope(scratch());
    String n;
    n.appendf("content-%s", j.suffix);
    b.u(cls_str(n.str()), TgAlignContent).sort(po("align-content")).kw(Prop::AlignContent, (u8)j.a);
  }
  struct {
    const char* suffix;
    Align a;
  } selfs[] = {{"auto", Align::Auto}, {"start", Align::FlexStart}, {"end", Align::FlexEnd},
               {"center", Align::Center}, {"end-safe", Align::FlexEnd}, {"center-safe", Align::Center},
               {"stretch", Align::Stretch}, {"baseline", Align::Baseline}, {"baseline-last", Align::LastBaseline}};
  for (auto& j : selfs) {
    ArenaScope scope(scratch());
    String n1, n2;
    n1.appendf("self-%s", j.suffix);
    n2.appendf("justify-self-%s", j.suffix);
    b.u(cls_str(n1.str()), TgAlignSelf).sort(po("align-self")).kw(Prop::AlignSelf, (u8)j.a);
    if (j.a != Align::Baseline && j.a != Align::LastBaseline)
      b.u(cls_str(n2.str()), TgJustifySelf).sort(po("justify-self")).kw(Prop::JustifySelf, (u8)j.a);
  }
  struct {
    const char* suffix;
    Align a;
  } jitems[] = {{"normal", Align::Normal}, {"center", Align::Center}, {"start", Align::Start},
                {"end", Align::End}, {"center-safe", Align::Center}, {"end-safe", Align::End},
                {"stretch", Align::Stretch}};
  for (auto& j : jitems) {
    ArenaScope scope(scratch());
    String n;
    n.appendf("justify-items-%s", j.suffix);
    b.u(cls_str(n.str()), TgJustifyItems).sort(po("justify-items")).kw(Prop::JustifyItems, (u8)j.a);
  }
  struct {
    const char* suffix;
    Align a;
  } places[] = {{"center", Align::Center}, {"start", Align::Start}, {"end", Align::End},
                {"center-safe", Align::Center}, {"end-safe", Align::End}, {"between", Align::SpaceBetween},
                {"around", Align::SpaceAround}, {"evenly", Align::SpaceEvenly}, {"baseline", Align::Baseline},
                {"stretch", Align::Stretch}, {"auto", Align::Auto}};
  for (auto& j : places) {
    ArenaScope scope(scratch());
    String n1, n2, n3;
    n1.appendf("place-content-%s", j.suffix);
    n2.appendf("place-items-%s", j.suffix);
    n3.appendf("place-self-%s", j.suffix);
    bool spaced = j.a == Align::SpaceBetween || j.a == Align::SpaceAround || j.a == Align::SpaceEvenly;
    if (j.a != Align::Auto)
      b.u(cls_str(n1.str()), TgPlaceContent).sort(po("place-content")).kw(Prop::AlignContent, (u8)j.a).kw(Prop::JustifyContent, (u8)j.a);
    if (!spaced && j.a != Align::Auto)
      b.u(cls_str(n2.str()), TgPlaceItems).sort(po("place-items")).kw(Prop::AlignItems, (u8)j.a).kw(Prop::JustifyItems, (u8)j.a);
    if (!spaced && j.a != Align::Baseline)
      b.u(cls_str(n3.str()), TgPlaceSelf).sort(po("place-self")).kw(Prop::AlignSelf, (u8)j.a).kw(Prop::JustifySelf, (u8)j.a);
  }
  b.u("grid-flow-row", TgGridFlow).sort(po("grid-auto-flow")).kw(Prop::GridAutoFlow, (u8)GridFlow::Row);
  b.u("grid-flow-col", TgGridFlow).sort(po("grid-auto-flow")).kw(Prop::GridAutoFlow, (u8)GridFlow::Column);
  b.u("grid-flow-dense", TgGridFlow).sort(po("grid-auto-flow")).kw(Prop::GridAutoFlow, (u8)GridFlow::RowDense);
  b.u("grid-flow-row-dense", TgGridFlow).sort(po("grid-auto-flow")).kw(Prop::GridAutoFlow, (u8)GridFlow::RowDense);
  b.u("grid-flow-col-dense", TgGridFlow).sort(po("grid-auto-flow")).kw(Prop::GridAutoFlow, (u8)GridFlow::ColumnDense);
  // sizing keywords
  struct {
    const char* key;
    LenKind k;
    f32 pct, vw, vh;
  } sizes[] = {{"full", LenKind::Fixed, 100, 0, 0}, {"svw", LenKind::Fixed, 0, 100, 0},
               {"lvw", LenKind::Fixed, 0, 100, 0}, {"dvw", LenKind::Fixed, 0, 100, 0},
               {"svh", LenKind::Fixed, 0, 0, 100}, {"lvh", LenKind::Fixed, 0, 0, 100},
               {"dvh", LenKind::Fixed, 0, 0, 100}, {"min", LenKind::MinContent, 0, 0, 0},
               {"max", LenKind::MaxContent, 0, 0, 0}, {"fit", LenKind::FitContent, 0, 0, 0}};
  struct {
    const char* prefix;
    Prop p;
    u16 sort;
    u16 group;
  } dims[] = {{"w", Prop::Width, po("width"), TgW}, {"h", Prop::Height, po("height"), TgH},
              {"min-w", Prop::MinWidth, po("min-width"), TgMinW}, {"min-h", Prop::MinHeight, po("min-height"), TgMinH},
              {"max-w", Prop::MaxWidth, po("max-width"), TgMaxW}, {"max-h", Prop::MaxHeight, po("max-height"), TgMaxH}};
  for (auto& s : sizes) {
    ArenaScope scope(scratch());
    String n;
    n.appendf("size-%s", s.key);
    b.u(cls_str(n.str()), TgSize, 3).sort(po("height")).sort(po("width")).lenk(Prop::Width, s.k, 0, s.pct, s.vw, s.vh).lenk(Prop::Height, s.k, 0, s.pct, s.vw, s.vh);
    for (auto& d : dims) {
      String m;
      m.appendf("%s-%s", d.prefix, s.key);
      b.u(cls_str(m.str()), d.group).sort(d.sort).lenk(d.p, s.k, 0, s.pct, s.vw, s.vh);
    }
  }
  b.u("size-auto", TgSize, 3).sort(po("height")).sort(po("width")).lenk(Prop::Width, LenKind::Auto).lenk(Prop::Height, LenKind::Auto);
  b.u("w-auto", TgW).sort(po("width")).lenk(Prop::Width, LenKind::Auto);
  b.u("h-auto", TgH).sort(po("height")).lenk(Prop::Height, LenKind::Auto);
  b.u("min-w-auto", TgMinW).sort(po("min-width")).lenk(Prop::MinWidth, LenKind::Auto);
  b.u("min-h-auto", TgMinH).sort(po("min-height")).lenk(Prop::MinHeight, LenKind::Auto);
  b.u("h-lh", TgH).sort(po("height")).lenk(Prop::Height, LenKind::Fixed).e->decls[0].len.em = 1.5f;
  b.u("min-h-lh", TgMinH).sort(po("min-height")).lenk(Prop::MinHeight, LenKind::Fixed).e->decls[0].len.em = 1.5f;
  b.u("max-h-lh", TgMaxH).sort(po("max-height")).lenk(Prop::MaxHeight, LenKind::Fixed).e->decls[0].len.em = 1.5f;
  b.u("w-screen", TgW).sort(po("width")).lenk(Prop::Width, LenKind::Fixed, 0, 0, 100);
  b.u("min-w-screen", TgMinW).sort(po("min-width")).lenk(Prop::MinWidth, LenKind::Fixed, 0, 0, 100);
  b.u("max-w-screen", TgMaxW).sort(po("max-width")).lenk(Prop::MaxWidth, LenKind::Fixed, 0, 0, 100);
  b.u("h-screen", TgH).sort(po("height")).lenk(Prop::Height, LenKind::Fixed, 0, 0, 0, 100);
  b.u("min-h-screen", TgMinH).sort(po("min-height")).lenk(Prop::MinHeight, LenKind::Fixed, 0, 0, 0, 100);
  b.u("max-h-screen", TgMaxH).sort(po("max-height")).lenk(Prop::MaxHeight, LenKind::Fixed, 0, 0, 0, 100);
  b.u("max-w-none", TgMaxW).sort(po("max-width")).lenk(Prop::MaxWidth, LenKind::None);
  b.u("max-h-none", TgMaxH).sort(po("max-height")).lenk(Prop::MaxHeight, LenKind::None);
  b.u("max-w-prose", TgMaxW).sort(po("max-width")).lenk(Prop::MaxWidth, LenKind::Fixed).e->decls[0].len.em = 65 * 0.5f;
  b.u("container", TgNone).ignore();
  // typography
  b.u("italic", TgFontStyle).sort(po("font-style")).kw(Prop::FontStyle, 1);
  b.u("not-italic", TgFontStyle).sort(po("font-style")).kw(Prop::FontStyle, 0);
  b.u("text-left", TgTextAlignment).sort(po("text-align")).kw(Prop::TextAlign, (u8)TextAlign::Left);
  b.u("text-center", TgTextAlignment).sort(po("text-align")).kw(Prop::TextAlign, (u8)TextAlign::Center);
  b.u("text-right", TgTextAlignment).sort(po("text-align")).kw(Prop::TextAlign, (u8)TextAlign::Right);
  b.u("text-justify", TgTextAlignment).sort(po("text-align")).kw(Prop::TextAlign, (u8)TextAlign::Justify);
  b.u("text-start", TgTextAlignment).sort(po("text-align")).kw(Prop::TextAlign, (u8)TextAlign::Start);
  b.u("text-end", TgTextAlignment).sort(po("text-align")).kw(Prop::TextAlign, (u8)TextAlign::End);
  b.u("uppercase", TgTextTransform).sort(po("text-transform")).kw(Prop::TextTransform, (u8)TextTransform::Uppercase);
  b.u("lowercase", TgTextTransform).sort(po("text-transform")).kw(Prop::TextTransform, (u8)TextTransform::Lowercase);
  b.u("capitalize", TgTextTransform).sort(po("text-transform")).kw(Prop::TextTransform, (u8)TextTransform::Capitalize);
  b.u("normal-case", TgTextTransform).sort(po("text-transform")).kw(Prop::TextTransform, (u8)TextTransform::None);
  b.u("underline", TgTextDecoration).sort(po("text-decoration-line")).kw(Prop::TextDecorationLine, DecorationUnderline);
  b.u("overline", TgTextDecoration).sort(po("text-decoration-line")).kw(Prop::TextDecorationLine, DecorationOverline);
  b.u("line-through", TgTextDecoration).sort(po("text-decoration-line")).kw(Prop::TextDecorationLine, DecorationLineThrough);
  b.u("no-underline", TgTextDecoration).sort(po("text-decoration-line")).kw(Prop::TextDecorationLine, DecorationNone);
  b.u("decoration-solid", TgTextDecorationStyle).sort(po("text-decoration-style")).kw(Prop::TextDecorationStyle, (u8)LineStyle::Solid);
  b.u("decoration-double", TgTextDecorationStyle).sort(po("text-decoration-style")).kw(Prop::TextDecorationStyle, (u8)LineStyle::Double);
  b.u("decoration-dotted", TgTextDecorationStyle).sort(po("text-decoration-style")).kw(Prop::TextDecorationStyle, (u8)LineStyle::Dotted);
  b.u("decoration-dashed", TgTextDecorationStyle).sort(po("text-decoration-style")).kw(Prop::TextDecorationStyle, (u8)LineStyle::Dashed);
  b.u("decoration-wavy", TgTextDecorationStyle).sort(po("text-decoration-style")).kw(Prop::TextDecorationStyle, (u8)LineStyle::Wavy);
  b.u("decoration-auto", TgTextDecorationThickness).sort(po("text-decoration-thickness")).num(Prop::TextDecorationThickness, 0);
  b.u("decoration-from-font", TgTextDecorationThickness).sort(po("text-decoration-thickness")).num(Prop::TextDecorationThickness, 0);
  b.u("underline-offset-auto", TgUnderlineOffset).sort(po("text-underline-offset")).num(Prop::TextUnderlineOffset, 0);
  b.u("text-ellipsis", TgTextOverflow).sort(po("text-overflow")).kw(Prop::TextOverflow, (u8)TextOverflow::Ellipsis);
  b.u("text-clip", TgTextOverflow).sort(po("text-overflow")).kw(Prop::TextOverflow, (u8)TextOverflow::Clip);
  b.u("text-box-trim-none", TgTextBoxTrim).sort(po("text-box-trim")).kw(Prop::TextBoxTrim, (u8)TextBoxTrim::None);
  b.u("text-box-trim-start", TgTextBoxTrim).sort(po("text-box-trim")).kw(Prop::TextBoxTrim, (u8)TextBoxTrim::Start);
  b.u("text-box-trim-end", TgTextBoxTrim).sort(po("text-box-trim")).kw(Prop::TextBoxTrim, (u8)TextBoxTrim::End);
  b.u("text-box-trim-both", TgTextBoxTrim).sort(po("text-box-trim")).kw(Prop::TextBoxTrim, (u8)TextBoxTrim::Both);
  b.u("text-box-edge-text", TgTextBoxEdge).sort(po("text-box-edge")).kw(Prop::TextBoxEdge, (u8)TextBoxEdge::Text);
  b.u("text-box-edge-cap", TgTextBoxEdge).sort(po("text-box-edge")).kw(Prop::TextBoxEdge, (u8)TextBoxEdge::Cap);
  b.u("text-wrap", TgTextWrap).sort(po("text-wrap")).kw(Prop::TextWrapMode, 0);
  b.u("text-nowrap", TgTextWrap).sort(po("text-wrap")).kw(Prop::TextWrapMode, 1);
  b.u("text-balance", TgTextWrap).sort(po("text-wrap")).kw(Prop::TextWrapMode, 0);
  b.u("text-pretty", TgTextWrap).sort(po("text-wrap")).kw(Prop::TextWrapMode, 0);
  // white-space: collapse (0 collapse, 1 preserve, 2 preserve-breaks, 3 break-spaces) and wrap mode.
  struct {
    const char* name;
    u8 collapse, nowrap;
  } ws[] = {{"whitespace-normal", 0, 0}, {"whitespace-nowrap", 0, 1}, {"whitespace-pre", 1, 1},
            {"whitespace-pre-line", 2, 0}, {"whitespace-pre-wrap", 1, 0}, {"whitespace-break-spaces", 3, 0}};
  for (auto& w : ws) b.u(cstr(w.name), TgWhitespace).sort(po("white-space")).kw(Prop::WhiteSpaceCollapse, w.collapse).kw(Prop::TextWrapMode, w.nowrap);
  b.u("break-normal", TgBreak, 2).sort(po("overflow-wrap")).sort(po("word-break")).kw(Prop::OverflowWrap, (u8)OverflowWrap::Normal).kw(Prop::WordBreak, (u8)WordBreak::Normal);
  b.u("break-all", TgBreak).sort(po("word-break")).kw(Prop::WordBreak, (u8)WordBreak::BreakAll);
  b.u("break-keep", TgBreak).sort(po("word-break")).kw(Prop::WordBreak, (u8)WordBreak::KeepAll);
  b.u("break-words", TgBreak).sort(po("overflow-wrap")).kw(Prop::OverflowWrap, (u8)OverflowWrap::BreakWord);
  b.u("wrap-anywhere", TgWrap).sort(po("overflow-wrap")).kw(Prop::OverflowWrap, (u8)OverflowWrap::Anywhere);
  b.u("wrap-break-word", TgWrap).sort(po("overflow-wrap")).kw(Prop::OverflowWrap, (u8)OverflowWrap::BreakWord);
  b.u("wrap-normal", TgWrap).sort(po("overflow-wrap")).kw(Prop::OverflowWrap, (u8)OverflowWrap::Normal);
  b.u("tabular-nums", TgFvnSpacing, 2).sort(po("font-variant-numeric")).kw(Prop::FontVariantNumeric, 1);
  b.u("proportional-nums", TgFvnSpacing, 2).sort(po("font-variant-numeric")).kw(Prop::FontVariantNumeric, 0);
  b.u("normal-nums", TgFvnNormal).sort(po("font-variant-numeric")).kw(Prop::FontVariantNumeric, 0);
  // borders
  struct {
    const char* name;
    LineStyle s;
  } bstyles[] = {{"solid", LineStyle::Solid}, {"dashed", LineStyle::Dashed}, {"dotted", LineStyle::Dotted},
                 {"double", LineStyle::Double}, {"hidden", LineStyle::Hidden}, {"none", LineStyle::None}};
  for (auto& s : bstyles) {
    ArenaScope scope(scratch());
    String n;
    n.appendf("border-%s", s.name);
    b.u(cls_str(n.str()), TgBorderStyle, 2).sort(po("border-style")).kw(Prop::UtilityBorderStyle, (u8)s.s).kw(Prop::BorderStyle, (u8)s.s);
  }
  b.u("outline-hidden", TgOutlineStyle, 2).kw(Prop::UtilityOutlineStyle, (u8)LineStyle::None).kw(Prop::OutlineStyle, (u8)LineStyle::None);
  b.u("outline-none", TgOutlineStyle, 2).kw(Prop::UtilityOutlineStyle, (u8)LineStyle::None).kw(Prop::OutlineStyle, (u8)LineStyle::None);
  b.u("outline-solid", TgOutlineStyle, 2).kw(Prop::UtilityOutlineStyle, (u8)LineStyle::Solid).kw(Prop::OutlineStyle, (u8)LineStyle::Solid);
  b.u("outline-dashed", TgOutlineStyle, 2).kw(Prop::UtilityOutlineStyle, (u8)LineStyle::Dashed).kw(Prop::OutlineStyle, (u8)LineStyle::Dashed);
  b.u("outline-dotted", TgOutlineStyle, 2).kw(Prop::UtilityOutlineStyle, (u8)LineStyle::Dotted).kw(Prop::OutlineStyle, (u8)LineStyle::Dotted);
  b.u("outline-double", TgOutlineStyle, 2).kw(Prop::UtilityOutlineStyle, (u8)LineStyle::Double).kw(Prop::OutlineStyle, (u8)LineStyle::Double);
  b.u("ring-inset", TgRingWInset).kw(Prop::UtilityRingInset, KwInset);
  // transforms, transitions, filters
  b.u("translate-none", TgTranslateNone).sort(po("translate")).kw(Prop::Translate, KwNone);
  b.u("scale-none", TgScale).sort(po("scale")).kw(Prop::Scale, KwNone);
  b.u("rotate-none", TgRotate).sort(po("rotate")).kw(Prop::Rotate, KwNone);
  b.u("transform-none", TgTransform).sort(po("transform")).kw(Prop::Transform, KwNone);
  b.u("filter-none", TgFilter).sort(po("filter")).kw(Prop::Filter, KwNone);
  b.u("backdrop-filter-none", TgBackdropFilter).sort(po("backdrop-filter")).kw(Prop::BackdropFilter, KwNone);
  b.u("transition-none", TgTransition).sort(po("transition-property")).num(Prop::TransitionProperty, 0);
  b.u("duration-initial", TgDuration).kw(Prop::UtilityDuration, KwNone);
  b.u("will-change-auto", TgWillChange).ignore();
  // cursors
  struct {
    const char* name;
    CursorKind k;
  } cursors[] = {
      {"auto", CursorKind::Auto}, {"default", CursorKind::Default}, {"pointer", CursorKind::Pointer},
      {"wait", CursorKind::Wait}, {"text", CursorKind::Text}, {"move", CursorKind::Move},
      {"help", CursorKind::Help}, {"not-allowed", CursorKind::NotAllowed}, {"none", CursorKind::None},
      {"context-menu", CursorKind::Default}, {"progress", CursorKind::Progress}, {"cell", CursorKind::Crosshair},
      {"crosshair", CursorKind::Crosshair}, {"vertical-text", CursorKind::Text}, {"alias", CursorKind::Default},
      {"copy", CursorKind::Default}, {"no-drop", CursorKind::NotAllowed}, {"grab", CursorKind::Grab},
      {"grabbing", CursorKind::Grabbing}, {"all-scroll", CursorKind::Move}, {"col-resize", CursorKind::ColResize},
      {"row-resize", CursorKind::RowResize}, {"n-resize", CursorKind::NResize}, {"e-resize", CursorKind::EResize},
      {"s-resize", CursorKind::SResize}, {"w-resize", CursorKind::WResize}, {"ne-resize", CursorKind::NeswResize},
      {"nw-resize", CursorKind::NwseResize}, {"se-resize", CursorKind::NwseResize}, {"sw-resize", CursorKind::NeswResize},
      {"ew-resize", CursorKind::EwResize}, {"ns-resize", CursorKind::NsResize}, {"nesw-resize", CursorKind::NeswResize},
      {"nwse-resize", CursorKind::NwseResize}, {"zoom-in", CursorKind::ZoomIn}, {"zoom-out", CursorKind::ZoomOut},
  };
  for (auto& c : cursors) {
    ArenaScope scope(scratch());
    String n;
    n.appendf("cursor-%s", c.name);
    b.u(cls_str(n.str()), TgCursor).sort(po("cursor")).kw(Prop::Cursor, (u8)c.k);
  }
  // Scrollbars: scrollbar-width and scrollbar-gutter, then this library's (classes.h).
  {
    const u16 width = po("scrollbar-width"), gutter = po("scrollbar-gutter");
    struct {
      const char* name;
      u16 group;
      u16 order;
      Prop prop;
      u8 kw;
    } bars[] = {
        {"scrollbar-auto", TgScrollbarWidth, width, Prop::ScrollbarWidth, KwScrollbarAuto},
        {"scrollbar-thin", TgScrollbarWidth, width, Prop::ScrollbarWidth, KwScrollbarThin},
        {"scrollbar-none", TgScrollbarWidth, width, Prop::ScrollbarWidth, KwScrollbarNone},
        {"no-scrollbar", TgScrollbarWidth, width, Prop::ScrollbarWidth, KwScrollbarNone},  // component utility
        {"scrollbar-gutter-auto", TgScrollbarGutter, gutter, Prop::ScrollbarGutter, (u8)ScrollbarGutter::Auto},
        {"scrollbar-gutter-stable", TgScrollbarGutter, gutter, Prop::ScrollbarGutter, (u8)ScrollbarGutter::Stable},
        {"scrollbar-gutter-both", TgScrollbarGutter, gutter, Prop::ScrollbarGutter, (u8)ScrollbarGutter::Both},
        {"scrollbar-overlay", TgScrollbarGutter, gutter, Prop::ScrollbarGutter, (u8)ScrollbarGutter::Overlay},
        {"scrollbar-x-none", TgScrollbarHideX, width, Prop::ScrollbarHideX, 1},
        {"scrollbar-x-auto", TgScrollbarHideX, width, Prop::ScrollbarHideX, 0},
        {"scrollbar-y-none", TgScrollbarHideY, width, Prop::ScrollbarHideY, 1},
        {"scrollbar-y-auto", TgScrollbarHideY, width, Prop::ScrollbarHideY, 0},
        {"scrollbar-show-hover", TgScrollbarShow, width, Prop::ScrollbarShow, (u8)ScrollbarShow::Hover},
        {"scrollbar-show-scroll", TgScrollbarShow, width, Prop::ScrollbarShow, (u8)ScrollbarShow::Scroll},
        {"scrollbar-show-auto", TgScrollbarShow, width, Prop::ScrollbarShow, (u8)ScrollbarShow::Auto},
        {"scrollbar-show-always", TgScrollbarShow, width, Prop::ScrollbarShow, (u8)ScrollbarShow::Always},
    };
    for (auto& e : bars) b.u(cstr(e.name), e.group).sort(e.order).kw(e.prop, e.kw);
  }
  // Accepted, no effect on Style.
  const char* ignored[] = {
      "appearance-none", "appearance-auto", "resize-none", "resize-x", "resize-y", "resize", "scroll-auto",
      "scroll-smooth", "snap-none", "snap-x", "snap-y", "snap-both", "snap-mandatory", "snap-proximity", "snap-start",
      "snap-end", "snap-center", "snap-align-none", "snap-normal", "snap-always", "touch-pinch-zoom",
      "will-change-scroll", "will-change-contents", "will-change-transform",
      "overscroll-auto", "overscroll-contain", "overscroll-none", "overscroll-x-auto", "overscroll-x-contain",
      "overscroll-x-none", "overscroll-y-auto", "overscroll-y-contain", "overscroll-y-none", "list-image-none",
      "contain-none", "contain-content", "contain-strict", "contain-size", "contain-inline-size", "contain-layout",
      "contain-paint", "contain-style", "float-start", "float-end", "float-right",
      "float-left", "float-none", "clear-start", "clear-end", "clear-right", "clear-left", "clear-both", "clear-none",
      "hyphens-none", "hyphens-manual", "hyphens-auto", "antialiased", "subpixel-antialiased", "ordinal",
      "slashed-zero", "lining-nums", "oldstyle-nums", "diagonal-fractions", "stacked-fractions",
      "box-decoration-slice", "box-decoration-clone", "bg-origin-border", "bg-origin-padding",
      "bg-origin-content", "bg-fixed", "bg-local", "bg-scroll", "transform", "transform-gpu", "transform-cpu",
      "transform-flat",
      "transform-3d", "backface-visible", "backface-hidden", "transition-discrete", "transition-normal",
      "forced-color-adjust-none", "forced-color-adjust-auto", "scheme-normal", "scheme-dark", "scheme-light",
      "scheme-light-dark", "scheme-only-dark", "scheme-only-light", "mix-blend-normal", "mix-blend-multiply",
      "mix-blend-screen", "mix-blend-darken", "mix-blend-lighten", "mix-blend-difference", "mix-blend-overlay",
      "shimmer", "shimmer-once", "shimmer-reverse", "shimmer-none",
      "running", "paused", "blur-in", "blur-out", "text-shadow-none", "drop-shadow-none",
      "mask-none", "translate-3d", "scale-3d",
  };
  for (const char* n : ignored) b.u(cstr(n), TgNone).ignore();
  // background-clip (text: the background fills the glyphs; the box clips paint as border-box),
  // background-size (gradients have no size of their own: auto, cover and contain are the box)
  // and background-position.
  b.u("bg-clip-text", TgBgClip).sort(po("background-clip")).kw(Prop::BackgroundClip, 1);
  const char* clips[] = {"bg-clip-border", "bg-clip-padding", "bg-clip-content"};
  for (const char* n : clips) b.u(cstr(n), TgBgClip).sort(po("background-clip")).kw(Prop::BackgroundClip, 0);
  const char* repeats[] = {"bg-repeat", "bg-no-repeat", "bg-repeat-x", "bg-repeat-y", "bg-repeat-space", "bg-repeat-round"};
  for (u8 i = 0; i < IW_COUNT(repeats); i++)
    b.u(cstr(repeats[i]), TgBgRepeat).sort(po("background-repeat")).kw(Prop::BackgroundRepeat, i);
  const char* bg_sizes[] = {"bg-auto", "bg-cover", "bg-contain"};
  for (const char* n : bg_sizes)
    b.u(cstr(n), TgBgSize).sort(po("background-size")).lenk(Prop::BackgroundSizeX, LenKind::Auto).lenk(Prop::BackgroundSizeY, LenKind::Auto);
  const struct {
    const char* name;
    f32 x, y;
  } positions[] = {{"bg-center", 50, 50},       {"bg-top", 50, 0},          {"bg-bottom", 50, 100},
                   {"bg-left", 0, 50},          {"bg-right", 100, 50},      {"bg-top-left", 0, 0},
                   {"bg-top-right", 100, 0},    {"bg-bottom-left", 0, 100}, {"bg-bottom-right", 100, 100},
                   {"bg-left-top", 0, 0},       {"bg-right-top", 100, 0},   {"bg-left-bottom", 0, 100},
                   {"bg-right-bottom", 100, 100}};
  for (auto& p : positions)
    b.u(cstr(p.name), TgBgPosition).sort(po("background-position")).lenk(Prop::BackgroundPositionX, LenKind::Fixed, 0, p.x).lenk(Prop::BackgroundPositionY, LenKind::Fixed, 0, p.y);
  // Gradients (the functional ones: gradient_family): no background image, no via stop, and the
  // bg-gradient-to-* names the class compiler keeps for bg-linear-to-*.
  b.u("bg-none", TgBgImage).sort(po("background-image")).kw(Prop::BackgroundImage, KwNone);
  b.u("via-none", TgGradientVia).sort(po("--iw-gradient-via-stops")).kw(Prop::UtilityGradientViaStops, 0);
  for (u32 i = 0; i < IW_COUNT(kLinearDirections); i++) {
    String n;
    n.appendf("bg-gradient-%s", kLinearDirections[i].name);
    String pos;
    pos.appendf("%s in oklab", kLinearDirections[i].css);
    b.u(cls_str(n.str()), TgBgImage, 2).sort(po("--iw-gradient-position")).sort(po("background-image"));
    b.add(Prop::UtilityGradientPosition, DeclKind::Text).text = cls_str(pos.str());
    b.add(Prop::BackgroundImage, DeclKind::Composed).kw = KwImageLinear;
  }
}

StaticTable& statics() {
  static StaticTable t;
  if (t.entries.len == 0) {
    SharedAlloc shared;
    build_static(t);
  }
  return t;
}

constexpr Prop kPaddings[] = {Prop::PaddingTop, Prop::PaddingRight, Prop::PaddingBottom, Prop::PaddingLeft};
constexpr Prop kMargins[] = {Prop::MarginTop, Prop::MarginRight, Prop::MarginBottom, Prop::MarginLeft};
constexpr Prop kBorderWidths[] = {Prop::BorderTopWidth, Prop::BorderRightWidth, Prop::BorderBottomWidth, Prop::BorderLeftWidth};

bool special_static(u8 special, Out& o) {
  switch (special) {
    case SpSrOnly:
      o.kw(Prop::Position, (u8)Position::Absolute);
      o.px(Prop::Width, 1);
      o.px(Prop::Height, 1);
      for (Prop p : kPaddings) o.px(p, 0);
      for (Prop p : kMargins) o.px(p, -1);
      o.kw(Prop::OverflowX, (u8)Overflow::Hidden);
      o.kw(Prop::OverflowY, (u8)Overflow::Hidden);
      o.kw(Prop::ClipPath, 1);
      o.kw(Prop::WhiteSpaceCollapse, 0);
      o.kw(Prop::TextWrapMode, 1);
      for (Prop p : kBorderWidths) o.px(p, 0);
      o.sort(po("position")), o.sort(po("margin")), o.sort(po("height")), o.sort(po("width"));
      o.sort(po("overflow")), o.sort(po("border-width")), o.sort(po("padding")), o.sort(po("white-space"));
      return true;
    case SpNotSrOnly:
      o.kw(Prop::Position, (u8)Position::Static);
      o.add(Prop::Width, DeclKind::Length).kw = (u8)LenKind::Auto;
      o.add(Prop::Height, DeclKind::Length).kw = (u8)LenKind::Auto;
      for (Prop p : kPaddings) o.px(p, 0);
      for (Prop p : kMargins) o.px(p, 0);
      o.kw(Prop::OverflowX, (u8)Overflow::Visible);
      o.kw(Prop::OverflowY, (u8)Overflow::Visible);
      o.kw(Prop::ClipPath, 0);
      o.kw(Prop::WhiteSpaceCollapse, 0);
      o.kw(Prop::TextWrapMode, 0);
      o.sort(po("position")), o.sort(po("margin")), o.sort(po("height")), o.sort(po("width"));
      o.sort(po("overflow")), o.sort(po("padding")), o.sort(po("white-space"));
      return true;
    case SpTruncate:
      o.kw(Prop::OverflowX, (u8)Overflow::Hidden);
      o.kw(Prop::OverflowY, (u8)Overflow::Hidden);
      o.kw(Prop::TextOverflow, (u8)TextOverflow::Ellipsis);
      o.kw(Prop::TextWrapMode, 1);
      o.sort(po("overflow")), o.sort(po("text-overflow")), o.sort(po("white-space"));
      return true;
    default:
      return false;
  }
}

bool static_utility(Str name, Out& o) {
  StaticTable& t = statics();
  u32* i = t.index.find(name);
  if (!i) return false;
  const StaticEntry& e = t.entries[*i];
  o.group = e.group;
  o.count = e.count;
  o.ignored = e.ignored;
  if (e.special) return special_static(e.special, o);
  for (u32 k = 0; k < e.n; k++) o.decls[o.n++] = e.decls[k];
  for (u32 k = 0; k < e.norder; k++) o.sort(e.order[k]);
  return true;
}

// ---------------------------------------------------------------------------------------------
// Functional utilities: root names, then a handler per root.

// The shared roots (ui/class_check.h), then the ignored ones (kIgnoredRoots: one handler).
#define IW_ROOTS(X) IW_CLASS_ROOTS(X) X(Ignored, "")

enum Root : u16 {
#define IW_ROOT_ENUM(id, name) R##id,
  IW_ROOTS(IW_ROOT_ENUM)
#undef IW_ROOT_ENUM
      RCount
};

using class_check::kIgnoredRoots;

struct RootTable {
  HashMap<Str, u16> map;
};

RootTable& roots() {
  static RootTable t;
  if (t.map.len == 0) {
    const char* names[] = {
#define IW_ROOT_NAME(id, name) name,
        IW_ROOTS(IW_ROOT_NAME)
#undef IW_ROOT_NAME
    };
    for (u16 i = 0; i < RIgnored; i++) t.map.set(cstr(names[i]), i);
    for (const char* n : kIgnoredRoots) t.map.set(cstr(n), RIgnored);
  }
  return t;
}

// Shorthands for handlers.
void sides4(Out& o, Prop top, const LenVal& v) {
  for (u32 i = 0; i < 4; i++) o.len((Prop)((u32)top + i), v);
}

bool inset_family(Root r, const Cand& c, Out& o) {
  LenVal v;
  if (c.value == "auto" && !c.negative && c.modifier.empty()) v.kind = LenKind::Auto;
  else if (!spacing_value(c, kAllowFraction | kAllowNegative | kAllowFull | kAllowPx, &v)) return false;
  switch (r) {
    case RInset:
      sides4(o, Prop::InsetTop, v), o.sort(po("inset")), o.group = TgInset;
      break;
    case RInsetX:
      o.len(Prop::InsetLeft, v), o.len(Prop::InsetRight, v), o.sort(po("inset-inline")), o.group = TgInsetX;
      break;
    case RInsetY:
      o.len(Prop::InsetTop, v), o.len(Prop::InsetBottom, v), o.sort(po("inset-block")), o.group = TgInsetY;
      break;
    case RInsetS:
    case RStart:
      o.len(Prop::InsetLeft, v), o.logical(o.n - 1), o.sort(po("inset-inline-start")), o.group = TgStart;
      break;
    case RInsetE:
    case REnd:
      o.len(Prop::InsetRight, v), o.logical(o.n - 1), o.sort(po("inset-inline-end")), o.group = TgEnd;
      break;
    case RTop:
      o.len(Prop::InsetTop, v), o.sort(po("top")), o.group = TgTop;
      break;
    case RRight:
      o.len(Prop::InsetRight, v), o.sort(po("right")), o.group = TgRight;
      break;
    case RBottom:
      o.len(Prop::InsetBottom, v), o.sort(po("bottom")), o.group = TgBottom;
      break;
    default:
      o.len(Prop::InsetLeft, v), o.sort(po("left")), o.group = TgLeft;
      break;
  }
  o.count = 1;
  return true;
}

bool padding_margin(Root r, const Cand& c, Out& o) {
  bool margin = r >= RM;
  LenVal v;
  if (margin && c.value == "auto" && !c.negative && c.modifier.empty()) v.kind = LenKind::Auto;
  else if (!spacing_value(c, kAllowPx | (margin ? kAllowNegative : 0), &v)) return false;
  Prop top = margin ? Prop::MarginTop : Prop::PaddingTop;
  Prop right = (Prop)((u32)top + 1), bottom = (Prop)((u32)top + 2), left = (Prop)((u32)top + 3);
  u32 k = margin ? (u32)(r - RM) : (u32)(r - RP);  // p px py ps pe pt pr pb pl
  static const u16 psort[] = {po("padding"), po("padding-inline"), po("padding-block"), po("padding-inline-start"),
                              po("padding-inline-end"), po("padding-top"), po("padding-right"), po("padding-bottom"),
                              po("padding-left")};
  static const u16 msort[] = {po("margin"), po("margin-inline"), po("margin-block"), po("margin-inline-start"),
                              po("margin-inline-end"), po("margin-top"), po("margin-right"), po("margin-bottom"),
                              po("margin-left")};
  static const u16 pgroups[] = {TgP, TgPx, TgPy, TgPs, TgPe, TgPt, TgPr, TgPb, TgPl};
  static const u16 mgroups[] = {TgM, TgMx, TgMy, TgMs, TgMe, TgMt, TgMr, TgMb, TgMl};
  switch (k) {
    case 0: sides4(o, top, v); break;
    case 1: o.len(left, v), o.len(right, v); break;
    case 2: o.len(top, v), o.len(bottom, v); break;
    case 3: o.len(left, v), o.logical(o.n - 1); break;
    case 4: o.len(right, v), o.logical(o.n - 1); break;
    case 5: o.len(top, v); break;
    case 6: o.len(right, v); break;
    case 7: o.len(bottom, v); break;
    default: o.len(left, v); break;
  }
  o.sort(margin ? msort[k] : psort[k]);
  o.group = margin ? mgroups[k] : pgroups[k];
  o.count = 1;
  return true;
}

bool sizing(Root r, const Cand& c, Out& o) {
  LenVal v;
  bool container = r == RW || r == RMinW || r == RMaxW;
  if (!spacing_value(c, kAllowFraction | kAllowPx | kAllowFull | (container ? kAllowContainer : 0), &v)) {
    if (r == RMaxW && c.value.len() > 7 && starts_with(c.value, "screen-") && c.modifier.empty()) {
      // max-w-screen-lg (legacy): the breakpoint width.
      if (!theme_breakpoint(sub(c.value, 7), &v.len.px)) return false;
    } else {
      return false;
    }
  }
  switch (r) {
    case RW: o.len(Prop::Width, v), o.sort(po("width")), o.group = TgW; break;
    case RH: o.len(Prop::Height, v), o.sort(po("height")), o.group = TgH; break;
    case RSize:
      o.len(Prop::Width, v), o.len(Prop::Height, v), o.sorts(po("height"), po("width")), o.group = TgSize;
      o.count = 3;
      return true;
    case RMinW: o.len(Prop::MinWidth, v), o.sort(po("min-width")), o.group = TgMinW; break;
    case RMinH: o.len(Prop::MinHeight, v), o.sort(po("min-height")), o.group = TgMinH; break;
    case RMaxW: o.len(Prop::MaxWidth, v), o.sort(po("max-width")), o.group = TgMaxW; break;
    default: o.len(Prop::MaxHeight, v), o.sort(po("max-height")), o.group = TgMaxH; break;
  }
  o.count = 1;
  return true;
}

// grid-column / grid-row and their start and end lines.
bool grid_lines(Root r, const Cand& c, Out& o) {
  bool col = r == RCol || r == RColSpan || r == RColStart || r == RColEnd;
  Prop start = col ? Prop::GridColumnStart : Prop::GridRowStart, end = col ? Prop::GridColumnEnd : Prop::GridRowEnd;
  auto line = [&](Prop p, i16 l, i16 s) {
    Decl& d = o.add(p, DeclKind::Line);
    d.line.line = l;
    d.line.span = s;
  };
  o.count = 1;
  if (r == RColSpan || r == RRowSpan) {
    if (c.negative) return false;
    if (c.value == "full" && c.modifier.empty()) {
      line(start, 1, 0), line(end, -1, 0);
    } else {
      i32 n;
      if (!int_value(c, &n) || n <= 0) return false;
      i16 sp = (i16)min(n, kMaxGridLine);
      line(start, 0, sp), line(end, 0, sp);
    }
    o.sort(col ? po("grid-column") : po("grid-row"));
    o.group = col ? TgColStartEnd : TgRowStartEnd;
    return true;
  }
  if (r == RColStart || r == RRowStart || r == RColEnd || r == RRowEnd) {
    bool is_start = r == RColStart || r == RRowStart;
    Prop p = is_start ? start : end;
    if (c.value == "auto" && !c.negative && c.modifier.empty()) {
      line(p, 0, 0);
    } else {
      i32 n;
      if (!int_value(c, &n)) return false;
      line(p, (i16)clamp(n, -kMaxGridLine, kMaxGridLine), 0);
    }
    o.sort(is_start ? (col ? po("grid-column-start") : po("grid-row-start")) : (col ? po("grid-column-end") : po("grid-row-end")));
    o.group = is_start ? (col ? TgColStart : TgRowStart) : (col ? TgColEnd : TgRowEnd);
    return true;
  }
  // col-auto, col-span-* are above; col-[...] / col-N: the grid-column shorthand.
  if (c.value == "auto" && !c.negative && c.modifier.empty()) {
    line(start, 0, 0), line(end, 0, 0);
  } else if (c.arbitrary) {
    Str parts[2];
    u32 n = segment(c.arb, '/', parts, 2);
    i16 lines[2][2] = {};
    for (u32 k = 0; k < n && k < 2; k++) {
      Str p = trim(parts[k]);
      f64 v;
      if (starts_with(p, "span ")) {
        if (!parse_number(sub(p, 5), &v)) return false;
        i32 sp = clamp_i32(v);
        if (sp <= 0) return false;
        lines[k][1] = (i16)min(sp, kMaxGridLine);
      } else if (p == "auto") {
      } else if (parse_number(p, &v)) {
        lines[k][0] = (i16)clamp(clamp_i32(v), -kMaxGridLine, kMaxGridLine);
      } else {
        return false;
      }
    }
    if (n == 1 && lines[0][1]) lines[1][1] = lines[0][1];  // "span 2" alone spans from auto
    line(start, lines[0][0], lines[0][1]), line(end, lines[1][0], lines[1][1]);
  } else {
    i32 v;
    if (!int_value(c, &v)) return false;
    line(start, (i16)clamp(v, -kMaxGridLine, kMaxGridLine), 0), line(end, 0, 0);
  }
  o.sort(col ? po("grid-column") : po("grid-row"));
  o.group = col ? TgColStartEnd : TgRowStartEnd;
  return true;
}

bool grid_template(Root r, const Cand& c, Out& o) {
  bool cols = r == RGridCols;
  Prop p = cols ? Prop::GridTemplateColumns : Prop::GridTemplateRows;
  o.sort(cols ? po("grid-template-columns") : po("grid-template-rows"));
  o.group = cols ? TgGridCols : TgGridRows;
  o.count = 1;
  if (c.negative || !c.modifier.empty()) return false;
  if (c.value == "none" || c.value == "subgrid") {
    o.add(p, DeclKind::Tracks).tracks = nullptr;
    return true;
  }
  TrackListB b;
  if (c.arbitrary) {
    if (!parse_track_list(c.arb, &b)) return false;
  } else {
    if (!is_positive_integer(c.value) || c.value == "0") return false;
    f64 n;
    parse_number(c.value, &n);
    if (n > 64) return false;
    for (u32 i = 0; i < (u32)n; i++) {
      Track& t = b.tracks[b.count++];
      t.min.kind = BreadthKind::Length;
      t.min.len = len_px(0);
      t.max.kind = BreadthKind::Fr;
      t.max.fr = 1;
    }
  }
  o.add(p, DeclKind::Tracks).tracks = intern_tracks(b);
  return true;
}

bool grid_auto(Root r, const Cand& c, Out& o) {
  bool cols = r == RAutoCols;
  Prop p = cols ? Prop::GridAutoColumns : Prop::GridAutoRows;
  o.sort(cols ? po("grid-auto-columns") : po("grid-auto-rows"));
  o.group = cols ? TgAutoCols : TgAutoRows;
  o.count = 1;
  if (c.negative || !c.modifier.empty()) return false;
  TrackListB b;
  b.count = 1;
  Track& t = b.tracks[0];
  if (c.value == "auto") {
    t.min.kind = t.max.kind = BreadthKind::Auto;
  } else if (c.value == "min") {
    t.min.kind = t.max.kind = BreadthKind::MinContent;
  } else if (c.value == "max") {
    t.min.kind = t.max.kind = BreadthKind::MaxContent;
  } else if (c.value == "fr") {
    t.min.kind = BreadthKind::Length;
    t.min.len = len_px(0);
    t.max.kind = BreadthKind::Fr;
    t.max.fr = 1;
  } else if (c.arbitrary) {
    b.count = 0;
    if (!parse_track_list(c.arb, &b)) return false;
  } else {
    LenVal v;
    if (!spacing_value(c, 0, &v) || v.expr) return false;
    t.min.kind = t.max.kind = BreadthKind::Length;
    t.min.len = t.max.len = len_px(v.len.px);
  }
  o.add(p, DeclKind::Tracks).tracks = intern_tracks(b);
  return true;
}

bool gap_family(Root r, const Cand& c, Out& o) {
  LenVal v;
  if (!spacing_value(c, kAllowPx, &v)) return false;
  if (r != RGapY) o.len(Prop::ColumnGap, v);
  if (r != RGapX) o.len(Prop::RowGap, v);
  o.sort(r == RGap ? po("gap") : r == RGapX ? po("column-gap") : po("row-gap"));
  o.group = r == RGap ? TgGap : r == RGapX ? TgGapX : TgGapY;
  o.count = 1;
  return true;
}

bool space_family(Root r, const Cand& c, Out& o) {
  o.child_target = true;
  bool x = r == RSpaceX || r == RSpaceXReverse;
  if (r == RSpaceXReverse || r == RSpaceYReverse) {
    if (!c.value.empty() || c.arbitrary || c.negative) return false;
    o.num(x ? Prop::UtilitySpaceXReverse : Prop::UtilitySpaceYReverse, 1);
    o.sort(x ? po("row-gap") : po("column-gap"));
    o.group = x ? TgSpaceXReverse : TgSpaceYReverse;
    o.count = 2;
    return true;
  }
  LenVal v;
  if (!spacing_value(c, kAllowPx | kAllowNegative, &v)) return false;
  o.num(x ? Prop::UtilitySpaceXReverse : Prop::UtilitySpaceYReverse, 0);
  Decl& a = o.add(x ? Prop::MarginLeft : Prop::MarginTop, v.expr ? DeclKind::Expr : DeclKind::Length);
  Decl& b2 = o.add(x ? Prop::MarginRight : Prop::MarginBottom, v.expr ? DeclKind::Expr : DeclKind::Length);
  Decl* both[] = {&a, &b2};
  for (Decl* d : both) {
    if (v.expr) d->expr = v.expr;
    else d->len = v.len, d->kw = (u8)LenKind::Fixed;
    d->var = x ? (u16)Prop::UtilitySpaceXReverse : (u16)Prop::UtilitySpaceYReverse;
  }
  a.flags = DeclSpaceStart;
  b2.flags = DeclSpaceEnd;
  if (x) a.flags |= DeclInline, b2.flags |= DeclInline;  // margin-inline-start / -end
  o.sort(x ? po("row-gap") : po("column-gap"));
  o.group = x ? TgSpaceX : TgSpaceY;
  o.count = 4;
  return true;
}

bool flex_family(Root r, const Cand& c, Out& o) {
  switch (r) {
    case RFlexR: {
      if (c.negative) return false;
      o.sort(po("flex"));
      o.group = TgFlex;
      o.count = 1;
      if (c.arbitrary) {
        Str parts[3];
        u32 n = segment(trim(c.arb), ' ', parts, 3);
        f64 g = 0, s = 1;
        LenVal basis;
        basis.len = lin_pct(0);  // omitted flex-basis: 0%
        if (n >= 1 && !parse_number(parts[0], &g)) return false;
        if (n >= 2 && !parse_number(parts[1], &s)) {
          if (!parse_length(parts[1], &basis)) return false;
          n = 0;
        }
        if (n == 3 && !parse_length(parts[2], &basis)) return false;
        o.num(Prop::FlexGrow, (f32)g), o.num(Prop::FlexShrink, (f32)s), o.len(Prop::FlexBasis, basis);
        return true;
      }
      if (!c.fraction.empty()) {
        LenVal v;
        if (!spacing_value(c, kAllowFraction, &v)) return false;
        o.num(Prop::FlexGrow, 1), o.num(Prop::FlexShrink, 1), o.len(Prop::FlexBasis, v);
        return true;
      }
      if (!c.modifier.empty() || !is_positive_integer(c.value)) return false;
      f64 g;
      parse_number(c.value, &g);
      LenVal basis;  // flex: <number> is <number> 1 0%
      basis.len = lin_pct(0);
      o.num(Prop::FlexGrow, (f32)g), o.num(Prop::FlexShrink, 1), o.len(Prop::FlexBasis, basis);
      return true;
    }
    case RBasis: {
      LenVal v;
      if (!spacing_value(c, kAllowFraction | kAllowPx | kAllowFull | kAllowContainer, &v)) return false;
      o.len(Prop::FlexBasis, v), o.sort(po("flex-basis")), o.group = TgBasis, o.count = 1;
      return true;
    }
    default: {  // grow, shrink, flex-grow, flex-shrink: default 1, bare integers, arbitrary numbers
      bool grow = r == RGrow || r == RFlexGrow;
      f64 v = 1;
      if (c.negative || !c.modifier.empty()) return false;
      const Expr* e = var_value(c);
      if (c.arbitrary && !e) {
        if (!parse_number(c.arb, &v)) return false;
      } else if (!c.value.empty()) {
        if (!is_positive_integer(c.value)) return false;
        parse_number(c.value, &v);
      }
      num_or_expr(o, grow ? Prop::FlexGrow : Prop::FlexShrink, (f32)v, e);
      o.sort(grow ? po("flex-grow") : po("flex-shrink"));
      o.group = grow ? TgGrow : TgShrink;
      o.count = 1;
      return true;
    }
  }
}

bool typography(Root r, const Cand& c, Out& o) {
  switch (r) {
    case RFont: {
      if (c.negative || !c.modifier.empty()) return false;
      if (c.arbitrary) {
        f64 w;
        if (c.hint == "family-name" || c.hint == "generic-name" || (c.hint.empty() && !parse_number(c.arb, &w))) {
          Str v = trim(c.arb);
          FontFamily f;
          if (find(v, Str("mono")) >= 0) f = FontFamily::Mono;
          else if (find(v, Str("serif")) >= 0 && find(v, Str("sans")) < 0) f = FontFamily::Serif;
          else f = FontFamily::Sans;
          o.kw(Prop::FontFamily, (u8)f), o.sort(po("font-family")), o.group = TgFontFamily, o.count = 1;
          return true;
        }
        if (!parse_number(c.arb, &w)) {
          if (c.arb == "bolder" || c.arb == "lighter") {
            o.kw(Prop::FontWeight, c.arb == "bolder" ? KwBolder : KwLighter);
            o.sort(po("font-weight")), o.group = TgFontWeight, o.count = 2;
            return true;
          }
          return false;
        }
        o.num(Prop::FontWeight, (f32)w), o.sort(po("font-weight")), o.group = TgFontWeight, o.count = 2;
        return true;
      }
      if (c.value == "sans" || c.value == "serif" || c.value == "mono") {
        FontFamily f = c.value == "sans" ? FontFamily::Sans : c.value == "serif" ? FontFamily::Serif : FontFamily::Mono;
        o.kw(Prop::FontFamily, (u8)f), o.sort(po("font-family")), o.group = TgFontFamily, o.count = 1;
        return true;
      }
      u16 w;
      if (!theme_font_weight(c.value, &w)) return false;
      o.num(Prop::FontWeight, w), o.sort(po("font-weight")), o.group = TgFontWeight, o.count = 2;
      return true;
    }
    case RText: {
      if (c.negative) return false;
      // Arbitrary: color unless it looks like a length or percentage (or the hint says so).
      bool size = false;
      if (c.arbitrary) {
        if (c.hint == "length" || c.hint == "size" || c.hint == "percentage" || c.hint == "absolute-size")
          size = true;
        else if (c.hint.empty() && !looks_like_color(c.arb) && (looks_like_length(c.arb) || looks_like_percentage(c.arb)))
          size = true;
      }
      if (c.arbitrary && size) {
        LenVal v;
        if (!parse_length(c.arb, &v) || v.kind != LenKind::Fixed) return false;
        o.len(Prop::FontSize, v);
        o.sort(po("font-size")), o.group = TgFontSize, o.count = 1;
        if (!c.modifier.empty()) {
          if (!c.fraction.empty()) return false;
          LenVal lh;
          f64 ratio;
          if (c.modifier[0] == '[' && c.modifier[c.modifier.len() - 1] == ']') {
            ArenaScope scope(scratch());
            Str m = decode_arbitrary(sub(c.modifier, 1, c.modifier.len() - 2));
            if (parse_number(m, &ratio)) {
              o.num(Prop::LineHeight, (f32)ratio);
            } else {
              if (!parse_length(m, &lh)) return false;
              o.len(Prop::LineHeight, lh);
            }
          } else if (theme_leading(c.modifier, (f32*)&lh.len.px)) {
            o.num(Prop::LineHeight, lh.len.px);
          } else if (c.modifier == "none") {
            o.num(Prop::LineHeight, 1);
          } else if (is_quarter_multiple(c.modifier, &ratio)) {
            o.px(Prop::LineHeight, (f32)(ratio * kSpacingPx));
          } else {
            return false;
          }
          o.count = 2;
        }
        return true;
      }
      if (c.arbitrary || !c.value.empty()) {
        ColorVal col;
        Cand cc = c;
        if (color_value(cc, &col)) {
          o.color(Prop::Color, col), o.sort(po("color")), o.group = TgTextColor, o.count = 1;
          return true;
        }
      }
      if (c.arbitrary) return false;
      f32 size_px, ratio;
      if (!theme_text_size(c.value, &size_px, &ratio)) return false;
      o.px(Prop::FontSize, size_px);
      o.sort(po("font-size")), o.group = TgFontSize;
      if (c.modifier.empty()) {
        Decl& d = o.add(Prop::LineHeight, DeclKind::VarOr);
        d.var = (u16)Prop::UtilityLeading;
        d.num = ratio;
        o.count = 2;
        return true;
      }
      f64 m;
      if (c.modifier[0] == '[' && c.modifier[c.modifier.len() - 1] == ']') {
        ArenaScope scope(scratch());
        Str mv = decode_arbitrary(sub(c.modifier, 1, c.modifier.len() - 2));
        LenVal lh;
        if (parse_number(mv, &m)) o.num(Prop::LineHeight, (f32)m);
        else if (parse_length(mv, &lh)) o.len(Prop::LineHeight, lh);
        else return false;
      } else if (theme_leading(c.modifier, &ratio)) {
        o.num(Prop::LineHeight, ratio);
      } else if (c.modifier == "none") {
        o.num(Prop::LineHeight, 1);
      } else if (is_quarter_multiple(c.modifier, &m)) {
        o.px(Prop::LineHeight, (f32)(m * kSpacingPx));
      } else {
        return false;
      }
      o.count = 2;
      return true;
    }
    case RTracking: {
      if (!c.modifier.empty()) return false;
      LenVal v;
      if (c.arbitrary) {
        if (!arbitrary_length(c, &v)) return false;
      } else {
        f32 em;
        if (!theme_tracking(c.value, &em)) return false;
        v.len.em = c.negative ? -em : em;
      }
      o.len(Prop::LetterSpacing, v), o.sort(po("letter-spacing")), o.group = TgTracking, o.count = 2;
      return true;
    }
    case RLeading: {
      if (c.negative || !c.modifier.empty()) return false;
      o.sort(po("line-height")), o.group = TgLeading, o.count = 2;
      f32 ratio;
      f64 num;
      if (c.value == "none") {
        o.num(Prop::UtilityLeading, 1), o.num(Prop::LineHeight, 1);
        return true;
      }
      if (!c.arbitrary && theme_leading(c.value, &ratio)) {
        o.num(Prop::UtilityLeading, ratio), o.num(Prop::LineHeight, ratio);
        return true;
      }
      if (c.arbitrary && parse_number(c.arb, &num)) {
        o.num(Prop::UtilityLeading, (f32)num), o.num(Prop::LineHeight, (f32)num);
        return true;
      }
      LenVal v;
      if (!spacing_value(c, kAllowPx, &v)) return false;
      o.len(Prop::UtilityLeading, v), o.len(Prop::LineHeight, v);
      return true;
    }
    case RDecoration: {
      if (c.negative) return false;
      bool thickness = false;
      if (c.arbitrary) thickness = c.hint == "length" || c.hint == "percentage" ||
                                   (c.hint.empty() && (looks_like_length(c.arb) || looks_like_percentage(c.arb)));
      else thickness = is_positive_integer(c.value);
      if (thickness) {
        if (!c.modifier.empty()) return false;
        LenVal v;
        if (c.arbitrary) {
          if (!parse_length(c.arb, &v)) return false;
        } else {
          f64 n;
          parse_number(c.value, &n);
          v.len.px = (f32)n;
        }
        num_or_expr(o, Prop::TextDecorationThickness, v.len.px + v.len.em * kRemPx, v.expr);
        o.sort(po("text-decoration-thickness")), o.group = TgTextDecorationThickness, o.count = 1;
        return true;
      }
      ColorVal col;
      if (!color_value(c, &col)) return false;
      o.color(Prop::TextDecorationColor, col), o.sort(po("text-decoration-color")), o.group = TgTextDecorationColor;
      o.count = 1;
      return true;
    }
    case RUnderlineOffset: {
      if (!c.modifier.empty()) return false;
      if (const Expr* e = var_value(c)) {
        o.add(Prop::TextUnderlineOffset, DeclKind::Expr).expr = e;
        o.sort(po("text-underline-offset")), o.group = TgUnderlineOffset, o.count = 1;
        return true;
      }
      LenVal v;
      if (c.arbitrary) {
        if (!arbitrary_length(c, &v) || v.expr) return false;
      } else {
        if (!is_positive_integer(c.value)) return false;
        f64 n;
        parse_number(c.value, &n);
        v.len.px = (f32)(c.negative ? -n : n);
      }
      o.num(Prop::TextUnderlineOffset, v.len.px + v.len.em * kRemPx);
      o.sort(po("text-underline-offset")), o.group = TgUnderlineOffset, o.count = 1;
      return true;
    }
    case RLineClamp: {
      if (c.negative || !c.modifier.empty()) return false;
      o.sort(po("overflow")), o.sort(po("display")), o.group = TgLineClamp, o.count = 4;
      if (c.value == "none") {
        o.kw(Prop::OverflowX, (u8)Overflow::Visible), o.kw(Prop::OverflowY, (u8)Overflow::Visible);
        o.kw(Prop::Display, (u8)Display::Block), o.num(Prop::LineClamp, 0);
        return true;
      }
      i32 n = 0;
      const Expr* e = var_value(c);
      if (!e && (!int_value(c, &n) || n < 0 || n > 255)) return false;
      o.kw(Prop::OverflowX, (u8)Overflow::Hidden), o.kw(Prop::OverflowY, (u8)Overflow::Hidden);
      o.kw(Prop::Display, (u8)Display::Block), num_or_expr(o, Prop::LineClamp, (f32)n, e);
      return true;
    }
    default:
      return false;
  }
}

// background-size (size) or background-position of the first layer of v: bg-size-[...],
// bg-[length:...], bg-position-[...], bg-[position:...].
bool background_layout(bool size, Str v, Out& o) {
  Str layers[2];
  segment(trim(v), ',', layers, 2);
  Str parts[3];
  u32 n = segment(trim(layers[0]), ' ', parts, 3);
  if (n == 0 || n > 2) return false;
  LenVal x, y;
  if (size) {
    Str a = trim(parts[0]), b = n == 2 ? trim(parts[1]) : Str("auto");
    if (n == 1 && (a == "cover" || a == "contain")) a = Str("auto");
    auto one = [](Str s, LenVal* out) {
      *out = {};
      if (s == "auto") return (out->kind = LenKind::Auto), true;
      return parse_length(s, out);
    };
    if (!one(a, &x) || !one(b, &y)) return false;
    o.len(Prop::BackgroundSizeX, x), o.len(Prop::BackgroundSizeY, y);
    o.sort(po("background-size")), o.group = TgBgSize, o.count = 1;
    return true;
  }
  x.len.pct = 50, y.len.pct = 50;
  auto axis = [](Str s, LenVal* out, bool horizontal) {
    *out = {};
    if (s == "center") return (out->len.pct = 50), true;
    if (s == (horizontal ? Str("left") : Str("top"))) return (out->len = lin_pct(0)), true;
    if (s == (horizontal ? Str("right") : Str("bottom"))) return (out->len.pct = 100), true;
    return parse_length(s, out);
  };
  Str a = trim(parts[0]);
  if (n == 1) {
    if (a == "top" || a == "bottom") {
      if (!axis(a, &y, false)) return false;
    } else if (!axis(a, &x, true)) {
      return false;
    }
  } else {
    Str b = trim(parts[1]);
    if (a == "top" || a == "bottom" || b == "left" || b == "right") swap(a, b);
    if (!axis(a, &x, true) || !axis(b, &y, false)) return false;
  }
  o.len(Prop::BackgroundPositionX, x), o.len(Prop::BackgroundPositionY, y);
  o.sort(po("background-position")), o.group = TgBgPosition, o.count = 1;
  return true;
}

// Color utilities without overloads: bg, fill, stroke, accent, caret, placeholder.
bool simple_color(Root r, const Cand& c, Out& o) {
  if (r == RStroke && !c.value.empty() && is_positive_integer(c.value) && c.modifier.empty()) {
    f64 w;
    parse_number(c.value, &w);
    o.num(Prop::StrokeWidth, (f32)w), o.sort(po("stroke-width")), o.group = TgStrokeW, o.count = 1;
    return true;
  }
  if (r == RStroke && c.arbitrary && (c.hint == "length" || c.hint == "number" || (c.hint.empty() && (looks_like_length(c.arb) || looks_like_number(c.arb))))) {
    LenVal v;
    if (!parse_length(c.arb, &v, true)) return false;
    num_or_expr(o, Prop::StrokeWidth, v.len.px, v.expr), o.sort(po("stroke-width")), o.group = TgStrokeW, o.count = 1;
    return true;
  }
  if (r == RFill && c.value == "none" && c.modifier.empty()) {
    o.color(Prop::Fill, color_fixed({0, 0, 0, 0})), o.sort(po("fill")), o.group = TgFill, o.count = 1;
    return true;
  }
  if (r == RStroke && c.value == "none" && c.modifier.empty()) {
    o.color(Prop::Stroke, color_fixed({0, 0, 0, 0})), o.sort(po("stroke")), o.group = TgStroke, o.count = 1;
    return true;
  }
  if (r == RAccent && c.value == "auto") {
    o.color(Prop::AccentColor, color_fixed({0, 0, 0, 0})), o.sort(po("accent-color")), o.group = TgAccent, o.count = 1;
    return true;
  }
  if (r == RBg && c.arbitrary) {
    // bg-[linear-gradient(...)] (radial-, conic-): a background image the cascade parses;
    // bg-[length:...] and bg-[position:...]: the background's size and position; url() is accepted
    // and ignored.
    Str v = trim(c.arb);
    if ((c.hint == "length" || c.hint == "size" || c.hint == "position") && c.modifier.empty())
      return background_layout(c.hint != "position", v, o);
    if ((c.hint.empty() || c.hint == "image") && c.modifier.empty() &&
        (starts_with(v, "linear-gradient(") || starts_with(v, "radial-gradient(") || starts_with(v, "conic-gradient("))) {
      o.add(Prop::BackgroundImage, DeclKind::Text).text = cls_str(v);
      o.sort(po("background-image")), o.group = TgBgImage, o.count = 1;
      return true;
    }
    if (!c.hint.empty() && c.hint != "color") return o.ignored = true;
    if (!looks_like_color(c.arb) && !starts_with(v, "var(") && !starts_with(v, "color-mix(")) return o.ignored = true;
  }
  ColorVal col;
  if (!color_value(c, &col)) return false;
  switch (r) {
    case RBg: o.color(Prop::BackgroundColor, col), o.sort(po("background-color")), o.group = TgBgColor; break;
    case RFill: o.color(Prop::Fill, col), o.sort(po("fill")), o.group = TgFill; break;
    case RStroke: o.color(Prop::Stroke, col), o.sort(po("stroke")), o.group = TgStroke; break;
    case RAccent: o.color(Prop::AccentColor, col), o.sort(po("accent-color")), o.group = TgAccent; break;
    case RCaret: o.color(Prop::CaretColor, col), o.sort(po("caret-color")), o.group = TgCaretColor; break;
    default: o.color(Prop::PlaceholderColor, col), o.sort(po("placeholder-color")), o.group = TgPlaceholderColor; break;
  }
  o.count = 1;
  return true;
}

// Gradients (the class compiler). bg-linear-<to-side | angle | [value] | (--var)>, bg-radial[-[value]] and
// bg-conic[-<angle> | -[value]] set --iw-gradient-position (with the interpolation method of their
// modifier: /srgb, /hsl, /oklab, /oklch, /longer, /shorter, /increasing, /decreasing, /[method];
// none: oklab) and background-image: <kind>-gradient(var(--iw-gradient-stops[, value])). from-*,
// via-* and to-* set their stop's color (theme colors with opacity modifiers, arbitrary colors) or
// position (n%, [length or percentage]), and which stops --iw-gradient-stops holds.
bool gradient_family(Root r, const Cand& c, Out& o) {
  if (r == RFrom || r == RVia || r == RTo) {
    u32 k = r == RFrom ? 0 : r == RVia ? 1 : 2;
    static const Prop colors[] = {Prop::UtilityGradientFrom, Prop::UtilityGradientVia, Prop::UtilityGradientTo};
    static const Prop positions[] = {Prop::UtilityGradientFromPosition, Prop::UtilityGradientViaPosition, Prop::UtilityGradientToPosition};
    static const u16 csort[] = {po("--iw-gradient-from"), po("--iw-gradient-via"), po("--iw-gradient-to")};
    static const u16 psort[] = {po("--iw-gradient-from-position"), po("--iw-gradient-via-position"),
                                po("--iw-gradient-to-position")};
    static const Tg cgroups[] = {TgGradientFrom, TgGradientVia, TgGradientTo};
    static const Tg pgroups[] = {TgGradientFromPos, TgGradientViaPos, TgGradientToPos};
    if (c.negative) return false;
    bool position = false;
    LenVal pos;
    Str pct = c.value.len() > 1 && c.value[c.value.len() - 1] == '%' ? sub(c.value, 0, c.value.len() - 1) : Str();
    if (c.arbitrary) {
      Str v = trim(c.arb);
      if (c.hint == "length" || c.hint == "percentage" ||
          (c.hint.empty() && (looks_like_length(v) || looks_like_percentage(v)))) {
        if (!c.modifier.empty() || !parse_length(v, &pos)) return false;
        position = true;
      }
    } else if (is_positive_integer(pct)) {  // from-10%
      if (!c.modifier.empty()) return false;
      f64 n;
      parse_number(pct, &n);
      pos.len.pct = (f32)n;
      position = true;
    }
    if (position) {
      o.len(positions[k], pos), o.sort(psort[k]), o.group = pgroups[k], o.count = 1;
      return true;
    }
    ColorVal col;
    if (!color_value(c, &col)) return false;
    o.color(colors[k], col);
    if (k == 1) o.kw(Prop::UtilityGradientViaStops, 1), o.kw(Prop::UtilityGradientStops, KwStopsVia);
    else o.kw(Prop::UtilityGradientStops, KwStopsOrDefault);
    o.sort(csort[k]), o.group = cgroups[k], o.count = k == 1 ? 3 : 2;
    return true;
  }
  u8 kind = r == RBgLinear ? KwImageLinear : r == RBgRadial ? KwImageRadial : KwImageConic;
  auto emit = [&](Str position, Str fallback) {
    if (starts_with(position, "var(")) {
      u16 id;
      Str fb;
      if (!var_ref(position, &id, &fb)) return false;
      css_var_decl(o, Prop::UtilityGradientPosition, id, fb);
    } else {
      o.add(Prop::UtilityGradientPosition, DeclKind::Text).text = cls_str(position);
    }
    Decl& d = o.add(Prop::BackgroundImage, DeclKind::Composed);
    d.kw = kind;
    d.text = cls_str(fallback);
    o.sorts(po("--iw-gradient-position"), po("background-image")), o.group = TgBgImage, o.count = 2;
    return true;
  };
  if (c.arbitrary) {  // the value is the position, and the gradient's arguments without stops
    if (!c.modifier.empty() || (c.negative && r != RBgLinear)) return false;
    Str v = trim(c.arb);
    if (c.negative) {
      f32 deg;
      if (!css_parse_angle(v, &deg)) return false;
      String n;
      n.appendf("%gdeg", (f64)-deg);
      return emit(n.str(), n.str());
    }
    return emit(v, v);
  }
  // The interpolation method of the modifier.
  String method;
  Str m = c.modifier;
  static const char* const kHues[] = {"longer", "shorter", "increasing", "decreasing"};
  static const char* const kSpaces[] = {"srgb", "hsl", "oklab", "oklch", "lab", "lch", "hwb", "srgb-linear"};
  auto listed = [&](const char* const* names, u32 n) {
    for (u32 i = 0; i < n; i++)
      if (m == cstr(names[i])) return true;
    return false;
  };
  if (m.empty()) method.append("in oklab");
  else if (listed(kHues, IW_COUNT(kHues))) method.appendf("in oklch %.*s hue", (int)m.len(), m.ptr);
  else if (listed(kSpaces, IW_COUNT(kSpaces))) method.appendf("in %.*s", (int)m.len(), m.ptr);
  else if (m.len() > 2 && m[0] == '[' && m[m.len() - 1] == ']') method.append(decode_arbitrary(sub(m, 1, m.len() - 2)));
  else return false;
  String position;
  if (r == RBgLinear) {
    if (c.value.empty()) return false;
    bool named = false;
    for (const LinearDirection& d : kLinearDirections)
      if (c.value == cstr(d.name)) {
        if (c.negative) return false;
        position.appendf("%s ", d.css);
        named = true;
      }
    if (!named) {
      if (!is_positive_integer(c.value)) return false;
      position.appendf("%s%.*sdeg ", c.negative ? "-" : "", (int)c.value.len(), c.value.ptr);
    }
  } else if (r == RBgConic) {
    if (!c.value.empty()) {
      if (!is_positive_integer(c.value)) return false;
      position.appendf("from %s%.*sdeg ", c.negative ? "-" : "", (int)c.value.len(), c.value.ptr);
    } else if (c.negative) {
      return false;
    }
  } else if (!c.value.empty() || c.negative) {
    return false;
  }
  position.append(method.str());
  return emit(position.str(), {});
}

// border, border-x/y/s/e/t/r/b/l: width (default 1px, integers px, arbitrary lengths) or color.
bool border_family(Root r, const Cand& c, Out& o) {
  if (c.negative) return false;
  static const Tg wgroups[] = {TgBorderW, TgBorderWX, TgBorderWY, TgBorderWS, TgBorderWE, TgBorderWT, TgBorderWR, TgBorderWB, TgBorderWL};
  static const Tg cgroups[] = {TgBorderColor, TgBorderColorX, TgBorderColorY, TgBorderColorS, TgBorderColorE,
                               TgBorderColorT, TgBorderColorR, TgBorderColorB, TgBorderColorL};
  static const u16 wsort[] = {po("border-width"), po("border-inline-width"), po("border-block-width"),
                              po("border-inline-start-width"), po("border-inline-end-width"), po("border-top-width"),
                              po("border-right-width"), po("border-bottom-width"), po("border-left-width")};
  static const u16 csort[] = {po("border-color"), po("border-inline-color"), po("border-block-color"),
                              po("border-inline-start-color"), po("border-inline-end-color"), po("border-top-color"),
                              po("border-right-color"), po("border-bottom-color"), po("border-left-color")};
  u32 k = (u32)(r - RBorder);
  // Sides as bits: 1 top, 2 right, 4 bottom, 8 left.
  static const u8 sides[] = {15, 10, 5, 8, 2, 1, 2, 4, 8};
  bool width = false;
  f32 px = 1;
  const Expr* var_width = nullptr;
  if (c.value.empty() && !c.arbitrary) {
    if (!c.modifier.empty()) return false;
    width = true;
  } else if (c.arbitrary) {
    if (c.hint == "length" || c.hint == "line-width" ||
        (c.hint.empty() && !looks_like_color(c.arb) && (looks_like_length(c.arb) || trim(c.arb) == "thin" || trim(c.arb) == "medium" || trim(c.arb) == "thick"))) {
      if (!c.modifier.empty()) return false;
      Str v = trim(c.arb);
      if (v == "thin") px = 1;
      else if (v == "medium") px = 3;
      else if (v == "thick") px = 5;
      else {
        LenVal lv;
        if (!parse_length(v, &lv) || lv.len.pct) return false;
        px = lv.len.px + lv.len.em * kRemPx;
        var_width = lv.expr;
      }
      width = true;
    }
  } else if (is_positive_integer(c.value) && c.modifier.empty()) {
    f64 n;
    parse_number(c.value, &n);
    px = (f32)n;
    width = true;
  }
  const bool logical = r == RBorderS || r == RBorderE;
  const u32 first = o.n;
  if (width) {
    for (u32 s = 0; s < 4; s++) {
      if (!(sides[k] & (1u << s))) continue;
      Prop bp = (Prop)((u32)Prop::BorderTopWidth + s);
      if (var_width) o.add(bp, DeclKind::Expr).expr = var_width;
      else o.px(bp, px);
    }
    if (logical) o.logical(first);
    Decl& d = o.add(Prop::BorderStyle, DeclKind::VarOr);  // border-style: var(--iw-border-style)
    d.var = (u16)Prop::UtilityBorderStyle;
    d.kw = (u8)LineStyle::Solid;
    o.sort(wsort[k]);
    o.sort(po("border-style"));
    o.group = wgroups[k];
    o.count = 2;
    return true;
  }
  ColorVal col;
  if (!color_value(c, &col)) return false;
  for (u32 s = 0; s < 4; s++)
    if (sides[k] & (1u << s)) o.color((Prop)((u32)Prop::BorderTopColor + s), col);
  if (logical) o.logical(first);
  o.sort(csort[k]);
  o.group = cgroups[k];
  o.count = 1;
  return true;
}

bool divide_family(Root r, const Cand& c, Out& o) {
  o.child_target = true;
  if (c.negative) return false;
  if (r == RDivideXReverse || r == RDivideYReverse) {
    if (!c.value.empty() || c.arbitrary) return false;
    o.num(r == RDivideXReverse ? Prop::UtilityDivideXReverse : Prop::UtilityDivideYReverse, 1);
    o.group = r == RDivideXReverse ? TgDivideXReverse : TgDivideYReverse;
    o.count = 1;
    return true;
  }
  if (r == RDivide) {
    // divide-<color> and divide-<style>.
    if (!c.arbitrary && c.modifier.empty()) {
      struct {
        const char* n;
        LineStyle s;
      } styles[] = {{"solid", LineStyle::Solid}, {"dashed", LineStyle::Dashed}, {"dotted", LineStyle::Dotted},
                    {"double", LineStyle::Double}, {"none", LineStyle::None}};
      for (auto& s : styles)
        if (c.value == cstr(s.n)) {
          o.kw(Prop::UtilityBorderStyle, (u8)s.s), o.kw(Prop::BorderStyle, (u8)s.s);
          o.sort(po("divide-style")), o.group = TgDivideStyle, o.count = 3;
          return true;
        }
    }
    ColorVal col;
    if (!color_value(c, &col)) return false;
    for (u32 s = 0; s < 4; s++) o.color((Prop)((u32)Prop::BorderTopColor + s), col);
    o.sort(po("divide-color")), o.group = TgDivideColor, o.count = 2;
    return true;
  }
  bool x = r == RDivideX;
  f32 px = 1;
  if (c.arbitrary) {
    LenVal lv;
    if (!parse_length(c.arb, &lv) || lv.expr) return false;
    px = lv.len.px + lv.len.em * kRemPx;
  } else if (!c.value.empty()) {
    if (!is_positive_integer(c.value) || !c.modifier.empty()) return false;
    f64 n;
    parse_number(c.value, &n);
    px = (f32)n;
  }
  o.num(x ? Prop::UtilityDivideXReverse : Prop::UtilityDivideYReverse, 0);
  Decl& a = o.add(x ? Prop::BorderLeftWidth : Prop::BorderTopWidth, DeclKind::Length);
  Decl& b = o.add(x ? Prop::BorderRightWidth : Prop::BorderBottomWidth, DeclKind::Length);
  Decl* both[] = {&a, &b};
  for (Decl* d : both) {
    d->len.px = px;
    d->kw = (u8)LenKind::Fixed;
    d->var = x ? (u16)Prop::UtilityDivideXReverse : (u16)Prop::UtilityDivideYReverse;
  }
  a.flags = DeclDivideStart;
  b.flags = DeclDivideEnd;
  if (x) a.flags |= DeclInline, b.flags |= DeclInline;  // border-inline-start-width / -end-width
  Decl& st = o.add(Prop::BorderStyle, DeclKind::VarOr);
  st.var = (u16)Prop::UtilityBorderStyle;
  st.kw = (u8)LineStyle::Solid;
  o.sort(x ? po("divide-x-width") : po("divide-y-width"));
  o.group = x ? TgDivideX : TgDivideY;
  o.count = 6;
  return true;
}

bool rounded_family(Root r, const Cand& c, Out& o) {
  if (c.negative || !c.modifier.empty()) return false;
  // Corners as bits: 1 top-left, 2 top-right, 4 bottom-right, 8 bottom-left (ltr for s/e).
  static const u8 corners[] = {15, 9, 6, 3, 6, 12, 9, 1, 2, 4, 8, 1, 2, 4, 8};
  static const u16 sorts[] = {po("border-radius"), po("border-start-start-radius"), po("border-start-end-radius"),
                              po("border-top-left-radius"), po("border-top-right-radius"),
                              po("border-bottom-right-radius"), po("border-top-left-radius"),
                              po("border-start-start-radius"), po("border-start-end-radius"),
                              po("border-end-end-radius"), po("border-end-start-radius"), po("border-top-left-radius"),
                              po("border-top-right-radius"), po("border-bottom-right-radius"),
                              po("border-bottom-left-radius")};
  static const Tg groups[] = {TgRounded, TgRoundedS, TgRoundedE, TgRoundedT, TgRoundedR, TgRoundedB, TgRoundedL,
                              TgRoundedSs, TgRoundedSe, TgRoundedEe, TgRoundedEs, TgRoundedTl, TgRoundedTr,
                              TgRoundedBr, TgRoundedBl};
  u32 k = (u32)(r - RRounded);
  bool logical = k == 1 || k == 2 || (k >= 7 && k <= 10);  // s, e, ss, se, ee, es
  LenVal v;
  if (c.arbitrary && (trim(c.arb) == "inherit" || trim(c.arb) == "initial" || trim(c.arb) == "unset")) {
    DeclKind kind = trim(c.arb) == "inherit" ? DeclKind::Inherit : DeclKind::Initial;
    for (u32 s = 0; s < 4; s++)
      if (corners[k] & (1u << s)) o.add((Prop)((u32)Prop::RadiusTopLeft + s), kind);
    if (logical) o.logical(0);
    o.sort(sorts[k]);
    o.group = groups[k];
    o.count = (k >= 1 && k <= 6) ? 2 : 1;
    return true;
  }
  if (c.value.empty() && !c.arbitrary) {
    v.len.px = 0.25f * kRemPx;  // the bare `rounded`: the compiler's --radius (0.25rem), not the component's token
  } else if (c.value == "none") {
    v.len.px = 0;
  } else if (c.value == "full") {
    v.len.px = 1e9f;  // calc(infinity * 1px): paint clamps to the box
  } else if (c.arbitrary) {
    if (!parse_length(c.arb, &v)) return false;
  } else {
    f32 px, factor;
    if (!theme_radius(c.value, &px, &factor)) return false;
    v = radius_value(px, factor);
  }
  for (u32 s = 0; s < 4; s++)
    if (corners[k] & (1u << s)) o.len((Prop)((u32)Prop::RadiusTopLeft + s), v);
  if (logical) o.logical(0);
  o.sort(sorts[k]);
  if (r == RRoundedT || r == RRoundedR || r == RRoundedB || r == RRoundedL || r == RRoundedS || r == RRoundedE) {
    // Two-corner utilities list both properties.
    static const u16 second[] = {0, po("border-end-start-radius"), po("border-end-end-radius"),
                                 po("border-top-right-radius"), po("border-bottom-right-radius"),
                                 po("border-bottom-left-radius"), po("border-bottom-left-radius")};
    o.sort(second[k]);
  }
  o.group = groups[k];
  o.count = (k >= 1 && k <= 6) ? 2 : 1;
  return true;
}

// Scrollbars: scrollbar-thumb-* and scrollbar-track-* colors, and this library's
// corner color, thicknesses, radii, insets, minimum thumb and timings (classes.h).
bool scrollbar_family(Root r, const Cand& c, Out& o) {
  const u16 width = po("scrollbar-width");
  switch (r) {
    case RScrollbarThumb:
    case RScrollbarTrack:
    case RScrollbarCorner: {
      ColorVal col;
      if (!color_value(c, &col)) return false;
      Prop p = r == RScrollbarThumb ? Prop::ScrollbarThumb : r == RScrollbarTrack ? Prop::ScrollbarTrack : Prop::ScrollbarCorner;
      o.color(p, col);
      o.sort(po("scrollbar-color"));
      o.group = r == RScrollbarThumb ? TgScrollbarThumb : r == RScrollbarTrack ? TgScrollbarTrack : TgScrollbarCorner;
      o.count = 2;  // the part color and scrollbar-color
      return true;
    }
    case RScrollbarW:
    case RScrollbarH:
    case RScrollbarSize: {
      LenVal v;
      if (!spacing_value(c, kAllowPx, &v)) return false;
      if (r != RScrollbarH) o.len(Prop::ScrollbarSizeY, v);
      if (r != RScrollbarW) o.len(Prop::ScrollbarSizeX, v);
      o.sort(width);
      o.group = r == RScrollbarW ? TgScrollbarW : r == RScrollbarH ? TgScrollbarH : TgScrollbarSize;
      o.count = r == RScrollbarSize ? 2 : 1;
      return true;
    }
    case RScrollbarThumbRounded:
    case RScrollbarTrackRounded: {
      if (c.negative || !c.modifier.empty()) return false;
      LenVal v;
      if (c.value.empty() && !c.arbitrary) {
        v.len.px = 0.25f * kRemPx;  // like the bare `rounded`
      } else if (c.value == "none") {
        v.len.px = 0;
      } else if (c.value == "full") {
        v.len.px = 1e9f;
      } else if (c.arbitrary) {
        if (!parse_length(c.arb, &v)) return false;
      } else {
        f32 px, factor;
        if (!theme_radius(c.value, &px, &factor)) return false;
        v = radius_value(px, factor);
      }
      o.len(r == RScrollbarThumbRounded ? Prop::ScrollbarThumbRadius : Prop::ScrollbarTrackRadius, v);
      o.sort(width);
      o.group = r == RScrollbarThumbRounded ? TgScrollbarThumbRounded : TgScrollbarTrackRounded;
      o.count = 1;
      return true;
    }
    case RScrollbarP: case RScrollbarPx: case RScrollbarPy: case RScrollbarPt: case RScrollbarPr:
    case RScrollbarPb: case RScrollbarPl: case RScrollbarM: case RScrollbarMx: case RScrollbarMy:
    case RScrollbarMt: case RScrollbarMr: case RScrollbarMb: case RScrollbarMl: {
      LenVal v;
      if (!spacing_value(c, kAllowPx, &v)) return false;
      bool margin = r >= RScrollbarM;
      u32 k = margin ? (u32)(r - RScrollbarM) : (u32)(r - RScrollbarP);
      // all, x, y, t, r, b, l as side bits: 1 top, 2 right, 4 bottom, 8 left
      static const u8 sides[] = {15, 10, 5, 1, 2, 4, 8};
      static const Tg pgroups[] = {TgScrollbarP, TgScrollbarPx, TgScrollbarPy, TgScrollbarPt, TgScrollbarPr,
                                   TgScrollbarPb, TgScrollbarPl};
      static const Tg mgroups[] = {TgScrollbarM, TgScrollbarMx, TgScrollbarMy, TgScrollbarMt, TgScrollbarMr,
                                   TgScrollbarMb, TgScrollbarMl};
      Prop first = margin ? Prop::ScrollbarMarginTop : Prop::ScrollbarPaddingTop;
      u32 n = 0;
      for (u32 s = 0; s < 4; s++)
        if (sides[k] & (1u << s)) o.len((Prop)((u32)first + s), v), n++;
      o.sort(width);
      o.group = margin ? mgroups[k] : pgroups[k];
      o.count = n;
      return true;
    }
    case RScrollbarThumbMin: {
      LenVal v;
      if (!spacing_value(c, kAllowPx, &v)) return false;
      o.len(Prop::ScrollbarThumbMin, v), o.sort(width), o.group = TgScrollbarThumbMin, o.count = 1;
      return true;
    }
    case RScrollbarDuration:
    case RScrollbarDelay: {
      f32 ms;
      if (!time_value(c, &ms)) return false;
      o.num(r == RScrollbarDuration ? Prop::ScrollbarDuration : Prop::ScrollbarDelay, ms);
      o.sort(width);
      o.group = r == RScrollbarDuration ? TgScrollbarDuration : TgScrollbarDelay;
      o.count = 1;
      return true;
    }
    default:
      return false;
  }
}

// Transition property names to TransitionBits.
u32 transition_bits(Str list) {
  Str parts[24];
  u32 n = segment(list, ',', parts, 24);
  u32 bits = 0;
  for (u32 i = 0; i < n && i < 24; i++) {
    Str p = trim(parts[i]);
    if (p == "all") return TransitionAll;
    if (p == "none") continue;
    if (p == "color") bits |= TransitionColor;
    else if (p == "background-color" || p == "background") bits |= TransitionBackground;
    else if (starts_with(p, "border-") && ends_with(p, "color")) bits |= TransitionBorderColor;
    else if (p == "border-color") bits |= TransitionBorderColor;
    else if (p == "outline-color" || p == "outline") bits |= TransitionOutlineColor;
    else if (p == "text-decoration-color") bits |= TransitionDecorationColor;
    else if (p == "fill" || p == "stroke") bits |= TransitionFillStroke;
    else if (p == "opacity") bits |= TransitionOpacity;
    else if (p == "box-shadow") bits |= TransitionShadow;
    else if (p == "background-position") bits |= TransitionBackgroundPosition;
    else if (p == "transform" || p == "translate" || p == "scale" || p == "rotate") bits |= TransitionTransform;
    else if (p == "filter" || p == "backdrop-filter" || p == "-webkit-backdrop-filter") bits |= TransitionFilter;
    else if (p == "width" || p == "min-width" || p == "max-width") bits |= TransitionWidth;
    else if (p == "height" || p == "min-height" || p == "max-height") bits |= TransitionHeight;
    else if (starts_with(p, "padding")) bits |= TransitionPadding;
    else if (starts_with(p, "margin")) bits |= TransitionMargin;
    else if (p == "top" || p == "right" || p == "bottom" || p == "left" || starts_with(p, "inset")) bits |= TransitionInset;
    else if (starts_with(p, "border-") && ends_with(p, "radius")) bits |= TransitionRadius;
    else if (p == "border-radius") bits |= TransitionRadius;
  }
  return bits;
}

constexpr u32 kTransitionDefault = TransitionColor | TransitionBackground | TransitionBorderColor | TransitionOutlineColor |
                                   TransitionDecorationColor | TransitionFillStroke | TransitionOpacity |
                                   TransitionShadow | TransitionTransform | TransitionFilter;

bool effects(Root r, const Cand& c, Out& o) {
  if (c.negative && r != ROutlineOffset) return false;
  switch (r) {
    case ROutline: {
      bool width = false;
      f32 px = 1;
      const Expr* var_width = nullptr;
      if (c.value.empty() && !c.arbitrary) {
        if (!c.modifier.empty()) return false;
        width = true;
      } else if (c.arbitrary) {
        if (c.hint == "length" || c.hint == "number" || c.hint == "percentage" ||
            (c.hint.empty() && !looks_like_color(c.arb) && (looks_like_length(c.arb) || looks_like_number(c.arb)))) {
          LenVal lv;
          if (!c.modifier.empty() || !parse_length(c.arb, &lv, true)) return false;
          px = lv.len.px + lv.len.em * kRemPx;
          var_width = lv.expr;
          width = true;
        }
      } else if (is_positive_integer(c.value) && c.modifier.empty()) {
        f64 n;
        parse_number(c.value, &n);
        px = (f32)n;
        width = true;
      }
      if (width) {
        Decl& d = o.add(Prop::OutlineStyle, DeclKind::VarOr);
        d.var = (u16)Prop::UtilityOutlineStyle;
        d.kw = (u8)LineStyle::Solid;
        num_or_expr(o, Prop::OutlineWidth, px, var_width);
        o.sort(po("outline-width")), o.group = TgOutlineW, o.count = 2;
        return true;
      }
      ColorVal col;
      if (!color_value(c, &col)) return false;
      o.color(Prop::OutlineColor, col), o.sort(po("outline-color")), o.group = TgOutlineColor, o.count = 1;
      return true;
    }
    case ROutlineOffset: {
      LenVal v;
      if (!c.modifier.empty()) return false;
      if (const Expr* e = var_value(c)) {
        o.add(Prop::OutlineOffset, DeclKind::Expr).expr = e;
        o.sort(po("outline-offset")), o.group = TgOutlineOffset, o.count = 1;
        return true;
      }
      if (c.arbitrary) {
        if (!arbitrary_length(c, &v) || v.expr) return false;
      } else {
        if (!is_positive_integer(c.value)) return false;
        f64 n;
        parse_number(c.value, &n);
        v.len.px = (f32)(c.negative ? -n : n);
      }
      o.num(Prop::OutlineOffset, v.len.px + v.len.em * kRemPx);
      o.sort(po("outline-offset")), o.group = TgOutlineOffset, o.count = 1;
      return true;
    }
    case RRing:
    case RInsetRing: {
      bool inset = r == RInsetRing;
      bool width = false;
      f32 px = 1;
      const Expr* var_width = nullptr;
      if (c.value.empty() && !c.arbitrary) {
        if (!c.modifier.empty()) return false;
        width = true;
      } else if (c.arbitrary) {
        if (c.hint == "length" || (c.hint.empty() && !looks_like_color(c.arb) && looks_like_length(c.arb))) {
          LenVal lv;
          if (!c.modifier.empty() || !parse_length(c.arb, &lv)) return false;
          px = lv.len.px + lv.len.em * kRemPx;
          var_width = lv.expr;
          width = true;
        }
      } else if (is_positive_integer(c.value) && c.modifier.empty()) {
        f64 n;
        parse_number(c.value, &n);
        px = (f32)n;
        width = true;
      }
      if (width) {
        num_or_expr(o, inset ? Prop::UtilityInsetRingShadow : Prop::UtilityRingShadow, px, var_width);
        o.kw(Prop::BoxShadow, KwComposed).kind = DeclKind::Composed;
        o.sort(po("box-shadow")), o.sort(inset ? po("--iw-inset-ring-shadow") : po("--iw-ring-shadow"));
        o.group = inset ? TgInsetRingW : TgRingW;
        o.count = 2;
        return true;
      }
      ColorVal col;
      if (!color_value(c, &col)) return false;
      o.color(inset ? Prop::UtilityInsetRingColor : Prop::UtilityRingColor, col);
      o.sort(inset ? po("--iw-inset-ring-color") : po("--iw-ring-color"));
      o.group = inset ? TgInsetRingColor : TgRingColor;
      o.count = 1;
      return true;
    }
    case RRingOffset: {
      bool width = false;
      f32 px = 0;
      const Expr* var_width = nullptr;
      if (c.arbitrary) {
        if (c.hint == "length" || (c.hint.empty() && !looks_like_color(c.arb) && looks_like_length(c.arb))) {
          LenVal lv;
          if (!c.modifier.empty() || !parse_length(c.arb, &lv)) return false;
          px = lv.len.px + lv.len.em * kRemPx;
          var_width = lv.expr;
          width = true;
        }
      } else if (is_positive_integer(c.value) && c.modifier.empty()) {
        f64 n;
        parse_number(c.value, &n);
        px = (f32)n;
        width = true;
      }
      if (width) {
        num_or_expr(o, Prop::UtilityRingOffsetWidth, px, var_width), o.num(Prop::UtilityRingOffsetShadow, 1);
        o.sort(po("--iw-ring-offset-width")), o.group = TgRingOffsetW, o.count = 2;
        return true;
      }
      ColorVal col;
      if (!color_value(c, &col)) return false;
      o.color(Prop::UtilityRingOffsetColor, col), o.sort(po("--iw-ring-offset-color")), o.group = TgRingOffsetColor, o.count = 1;
      return true;
    }
    case RShadow:
    case RInsetShadow: {
      bool inset = r == RInsetShadow;
      Prop layers_prop = inset ? Prop::UtilityInsetShadow : Prop::UtilityShadow;
      Prop color_prop = inset ? Prop::UtilityInsetShadowColor : Prop::UtilityShadowColor;
      Prop alpha_prop = inset ? Prop::UtilityInsetShadowAlpha : Prop::UtilityShadowAlpha;
      f32 alpha = 1;
      bool has_alpha = false;
      if (!c.modifier.empty()) {
        u16 va;
        if (!parse_alpha_modifier(c.modifier, &alpha, &va) || va) return false;
        has_alpha = true;
      }
      auto size = [&](ShadowValue sv) {
        if (has_alpha) o.num(alpha_prop, alpha);
        o.add(layers_prop, DeclKind::Shadows).shadows = sv;
        o.kw(Prop::BoxShadow, KwComposed).kind = DeclKind::Composed;
        o.sort(po("box-shadow")), o.sort(inset ? po("--iw-inset-shadow") : po("--iw-shadow"));
        o.group = inset ? TgInsetShadow : TgShadow;
        o.count = 3 + (has_alpha ? 1 : 0);
        return true;
      };
      const ThemeShadow* layers;
      u32 count;
      if (c.value.empty() && !c.arbitrary) {
        if (inset || !theme_shadow("", &layers, &count)) return false;
        return size(theme_shadow_value(layers, count, alpha, has_alpha));
      }
      if (c.value == "none" && !has_alpha) {
        o.add(layers_prop, DeclKind::Shadows).shadows = {};
        o.kw(Prop::BoxShadow, KwComposed).kind = DeclKind::Composed;
        o.sort(po("box-shadow")), o.sort(inset ? po("--iw-inset-shadow") : po("--iw-shadow"));
        o.group = inset ? TgInsetShadow : TgShadow;
        o.count = 3;
        return true;
      }
      if (c.value == "initial" && !has_alpha) {
        Decl& d = o.add(color_prop, DeclKind::Initial);
        (void)d;
        o.group = inset ? TgInsetShadowColor : TgShadowColor;
        o.count = 1;
        return true;
      }
      if (c.arbitrary && (c.hint == "color" || (c.hint.empty() && (looks_like_color(c.arb) || starts_with(trim(c.arb), "var("))))) {
        // falls through to the color branch
      } else if (c.arbitrary) {
        Array<ShadowLayer> list;
        if (!parse_shadow_list(c.arb, &list, inset)) return false;
        if (has_alpha)
          for (ShadowLayer& l : list) l.color.alpha = alpha;
        return size(persist_shadows(list));
      } else if (inset ? theme_inset_shadow(c.value, &layers, &count) : theme_shadow(c.value, &layers, &count)) {
        return size(theme_shadow_value(layers, count, alpha, has_alpha));
      }
      ColorVal col;
      if (!color_value(c, &col)) return false;
      col.utility_alpha = inset ? 2 : 1;  // color-mix(... var(--iw-shadow-alpha))
      o.color(color_prop, col);
      o.sort(inset ? po("--iw-inset-shadow-color") : po("--iw-shadow-color"));
      o.group = inset ? TgInsetShadowColor : TgShadowColor;
      o.count = 1;
      return true;
    }
    case ROpacity: {
      f32 v;
      if (!c.modifier.empty()) return false;
      if (c.arbitrary && starts_with(trim(c.arb), "var(")) {
        // opacity-(--o): a number or a percentage, evaluated by the cascade.
        LenVal lv;
        if (!parse_length(c.arb, &lv) || !lv.expr) return false;
        o.add(Prop::Opacity, DeclKind::Expr).expr = lv.expr;
        o.sort(po("opacity")), o.group = TgOpacity, o.count = 1;
        return true;
      }
      if (c.arbitrary) {
        if (!percent_factor(c, &v)) return false;
      } else {
        f64 q;
        if (!is_quarter_multiple(c.value, &q)) return false;
        v = (f32)(q / 100);
      }
      o.num(Prop::Opacity, clamp(v, 0.f, 1.f)), o.sort(po("opacity")), o.group = TgOpacity, o.count = 1;
      return true;
    }
    case RBlur:
    case RBackdropBlur: {
      bool back = r == RBackdropBlur;
      f32 px = 0;
      const Expr* e = nullptr;
      if (!c.modifier.empty()) return false;
      if (c.value.empty() && !c.arbitrary) px = 8;  // the deprecated --blur
      else if (c.value == "none") px = 0;
      else if (c.arbitrary) {
        LenVal lv;
        if (!parse_length(c.arb, &lv)) return false;
        px = lv.len.px + lv.len.em * kRemPx;
        e = lv.expr;
      } else if (!theme_blur(c.value, &px)) return false;
      num_or_expr(o, back ? Prop::UtilityBackdropBlur : Prop::UtilityBlur, px, e);
      o.kw(back ? Prop::BackdropFilter : Prop::Filter, KwComposed).kind = DeclKind::Composed;
      o.sort(back ? po("--iw-backdrop-blur") : po("--iw-blur")), o.sort(back ? po("backdrop-filter") : po("filter"));
      o.group = back ? TgBackdropBlur : TgBlur;
      o.count = 2;
      return true;
    }
    default:
      return false;
  }
}

// animate-[spin_2s_linear_infinite]: the shorthand over the built-in keyframes (there is no
// @keyframes rule to define others).
bool arbitrary_animation(Str v, Out& o) {
  struct {
    const char* name;
    AnimationName a;
  } frames[] = {{"spin", AnimationName::Spin},
                {"ping", AnimationName::Ping},
                {"pulse", AnimationName::Pulse},
                {"bounce", AnimationName::Bounce},
                {"enter", AnimationName::Enter},
                {"exit", AnimationName::Exit},
                {"accordion-down", AnimationName::AccordionDown},
                {"accordion-up", AnimationName::AccordionUp},
                {"collapsible-down", AnimationName::CollapsibleDown},
                {"collapsible-up", AnimationName::CollapsibleUp},
                {"caret-blink", AnimationName::CaretBlink},
                {"shimmer", AnimationName::Shimmer}};
  Str parts[12];
  u32 n = segment(trim(v), ' ', parts, 12);
  if (n > 12 || find(v, ',') >= 0) return false;  // one animation only
  bool named = false;
  AnimationName name = AnimationName::None;
  f32 times[2] = {0, 0};
  u32 ntimes = 0;
  u16 iterations = 1;
  Easing ease = kEaseCss;
  AnimationDirection direction = AnimationDirection::Normal;
  AnimationFill fill = AnimationFill::None;
  for (u32 i = 0; i < n; i++) {
    Str t = trim(parts[i]);
    if (t.empty()) continue;
    Num num;
    bool found = false;
    for (auto& f : frames)
      if (t == cstr(f.name)) name = f.a, named = found = true;
    if (found) continue;
    if (t == "none") {
      named = true;
      continue;
    }
    if (parse_easing(t, &ease)) continue;
    if (t == "infinite") {
      iterations = 0;
      continue;
    }
    if (t == "normal" || t == "running" || t == "paused") continue;
    if (t == "reverse" || t == "alternate" || t == "alternate-reverse") {
      direction = t == "reverse"     ? AnimationDirection::Reverse
                  : t == "alternate" ? AnimationDirection::Alternate
                                     : AnimationDirection::AlternateReverse;
      continue;
    }
    if (t == "forwards" || t == "backwards" || t == "both") {
      fill = t == "forwards" ? AnimationFill::Forwards : t == "backwards" ? AnimationFill::Backwards : AnimationFill::Both;
      continue;
    }
    if (parse_num(t, &num)) {
      if ((num.unit == "s" || num.unit == "ms") && ntimes < 2) {
        times[ntimes++] = (f32)(num.unit == "s" ? num.v * 1000 : num.v);
        continue;
      }
      if (num.unit.empty() && num.v >= 0) {
        iterations = (u16)min(num.v, 65535.0);
        continue;
      }
    }
    return false;
  }
  if (!named) return false;
  Decl& d = o.add(Prop::Animation, DeclKind::Keyword);
  d.kw = (u8)name;
  d.num = ntimes ? times[0] : 0;
  d.var = iterations;
  o.add(Prop::AnimationTiming, DeclKind::Easing).easing = ease;
  o.num(Prop::AnimationDelay, ntimes > 1 ? times[1] : 0);
  if (direction != AnimationDirection::Normal) o.kw(Prop::AnimationDirection, (u8)direction);
  if (fill != AnimationFill::None) o.kw(Prop::AnimationFill, (u8)fill);
  o.sort(po("animation")), o.group = TgAnimate, o.count = 1;
  return true;
}

bool motion(Root r, const Cand& c, Out& o) {
  if (c.negative && r != RTranslate && r != RTranslateX && r != RTranslateY && r != RScale && r != RScaleX &&
      r != RScaleY && r != RRotate && r != RSkew && r != RSkewX && r != RSkewY)
    return false;
  switch (r) {
    case RTransition: {
      if (!c.modifier.empty()) return false;
      u32 bits;
      if (c.value.empty() && !c.arbitrary) bits = kTransitionDefault;
      else if (c.value == "all") bits = TransitionAll;
      else if (c.value == "colors")
        bits = TransitionColor | TransitionBackground | TransitionBorderColor | TransitionOutlineColor |
               TransitionDecorationColor | TransitionFillStroke;
      else if (c.value == "opacity") bits = TransitionOpacity;
      else if (c.value == "shadow") bits = TransitionShadow;
      else if (c.value == "transform") bits = TransitionTransform;
      else if (c.arbitrary) bits = transition_bits(c.arb);
      else return false;
      Decl& p = o.add(Prop::TransitionProperty, DeclKind::Number);
      memcpy(&p.num, &bits, 4);
      Decl& e = o.add(Prop::TransitionTiming, DeclKind::VarOr);
      e.var = (u16)Prop::UtilityEase;
      e.easing = kDefaultEase;
      Decl& d = o.add(Prop::TransitionDuration, DeclKind::VarOr);
      d.var = (u16)Prop::UtilityDuration;
      d.num = kDefaultTransitionMs;
      o.sort(po("transition-property")), o.sort(po("transition-duration")), o.sort(po("transition-timing-function"));
      o.group = TgTransition, o.count = 3;
      return true;
    }
    case RDuration: {
      f32 ms;
      u16 id;
      Str fb;
      if (css_var_value(c, &id, &fb)) {
        css_var_decl(o, Prop::UtilityDuration, id, fb), css_var_decl(o, Prop::TransitionDuration, id, fb);
      } else {
        if (!time_value(c, &ms)) return false;
        o.num(Prop::UtilityDuration, ms), o.num(Prop::TransitionDuration, ms);
      }
      o.sort(po("transition-duration")), o.group = TgDuration, o.count = 2;
      return true;
    }
    case RDelay: {
      // the compiler's transition-delay and animation presets's animation delay.
      f32 ms;
      u16 id;
      Str fb;
      if (css_var_value(c, &id, &fb)) {
        css_var_decl(o, Prop::TransitionDelay, id, fb), css_var_decl(o, Prop::AnimationDelay, id, fb);
        css_var_decl(o, Prop::UtilityAnimationDelay, id, fb);
      } else {
        if (!time_value(c, &ms)) return false;
        o.num(Prop::TransitionDelay, ms), o.num(Prop::AnimationDelay, ms), o.num(Prop::UtilityAnimationDelay, ms);
      }
      o.sort(po("transition-delay")), o.group = TgDelay, o.count = 3;
      return true;
    }
    case REase: {
      Easing e;
      u16 id;
      Str fb;
      if (css_var_value(c, &id, &fb)) {
        css_var_decl(o, Prop::UtilityEase, id, fb), css_var_decl(o, Prop::TransitionTiming, id, fb);
      } else {
        if (!ease_value(c, &e)) return false;
        o.add(Prop::UtilityEase, DeclKind::Easing).easing = e;
        o.add(Prop::TransitionTiming, DeclKind::Easing).easing = e;
      }
      o.sort(po("transition-timing-function")), o.group = TgEase, o.count = 2;
      return true;
    }
    case RAnimate: {
      if (!c.modifier.empty()) return false;
      if (c.arbitrary) return arbitrary_animation(c.arb, o);
      constexpr Easing unfold_curve{0.20f, 0.50f, 0.30f, 1};
      constexpr Easing fold_curve{0.32f, 0, 0.76f, 0.64f};
      struct {
        const char* name;
        AnimationName a;
        f32 ms;
        u16 iterations;
        Easing ease;
        bool utility_vars;  // animation presets: duration, ease, delay and iterations come from --iw-* variables
        bool group;
      } table[] = {
          {"none", AnimationName::None, 0, 1, kEaseCss, false, true},
          {"spin", AnimationName::Spin, 1000, 0, kEaseLinear, false, true},
          {"ping", AnimationName::Ping, 1000, 0, {0, 0, 0.2f, 1}, false, true},
          {"pulse", AnimationName::Pulse, 2000, 0, {0.4f, 0, 0.6f, 1}, false, true},
          {"bounce", AnimationName::Bounce, 1000, 0, kEaseCss, false, true},
          {"in", AnimationName::Enter, 180, 1, anim_detail::kEnterCurve, true, false},
          {"out", AnimationName::Exit, 120, 1, anim_detail::kExitCurve, true, false},
          {"accordion-down", AnimationName::AccordionDown, 200, 1, unfold_curve, true, false},
          {"accordion-up", AnimationName::AccordionUp, 150, 1, fold_curve, true, false},
          {"collapsible-down", AnimationName::CollapsibleDown, 200, 1, unfold_curve, true, false},
          {"collapsible-up", AnimationName::CollapsibleUp, 150, 1, fold_curve, true, false},
          {"caret-blink", AnimationName::CaretBlink, 1250, 0, {0, 0, 0.58f, 1}, false, false},
          {"shimmer", AnimationName::Shimmer, 2000, 0, kEaseLinear, false, false},
      };
      for (auto& a : table) {
        if (c.value != cstr(a.name)) continue;
        Decl& d = o.add(Prop::Animation, DeclKind::Keyword);
        d.kw = (u8)a.a;
        d.flags = a.utility_vars ? 1 : 0;
        d.num = a.ms;
        d.var = a.iterations;
        o.add(Prop::AnimationTiming, DeclKind::Easing).easing = a.ease;
        o.sort(po("animation")), o.group = a.group ? TgAnimate : TgNone, o.count = 1;
        return true;
      }
      return false;
    }
    case RTranslate:
    case RTranslateX:
    case RTranslateY: {
      LenVal v;
      if (!spacing_value(c, kAllowFraction | kAllowNegative | kAllowPx | kAllowFull, &v)) return false;
      if (r != RTranslateY) o.len(Prop::UtilityTranslateX, v);
      if (r != RTranslateX) o.len(Prop::UtilityTranslateY, v);
      o.kw(Prop::Translate, KwComposed).kind = DeclKind::Composed;
      o.sort(po("translate"));
      o.sort(r == RTranslateY ? po("--iw-translate-y") : po("--iw-translate-x"));
      if (r == RTranslate) o.sort(po("--iw-translate-y"));
      o.group = r == RTranslate ? TgTranslate : r == RTranslateX ? TgTranslateX : TgTranslateY;
      o.count = r == RTranslate ? 3 : 2;
      return true;
    }
    case RScale:
    case RScaleX:
    case RScaleY: {
      f32 f = 1;
      const Expr* e = var_value(c);
      if (!e && !percent_factor(c, &f)) return false;
      if (r == RScale && c.arbitrary) {
        // scale-[1.02]: the scale property directly (both axes).
        num_or_expr(o, Prop::UtilityScaleX, f, e), num_or_expr(o, Prop::UtilityScaleY, f, e);
      } else {
        if (r != RScaleY) num_or_expr(o, Prop::UtilityScaleX, f, e);
        if (r != RScaleX) num_or_expr(o, Prop::UtilityScaleY, f, e);
      }
      o.kw(Prop::Scale, KwComposed).kind = DeclKind::Composed;
      o.sort(po("scale"));
      o.sort(r == RScaleY ? po("--iw-scale-y") : po("--iw-scale-x"));
      o.group = r == RScale ? TgScale : r == RScaleX ? TgScaleX : TgScaleY;
      o.count = r == RScale ? 4 : 2;
      return true;
    }
    case RRotate: {
      f32 deg;
      u16 id;
      Str fb;
      if (!c.negative && css_var_value(c, &id, &fb)) css_var_decl(o, Prop::Rotate, id, fb);
      else if (!angle_value(c, &deg)) return false;
      else o.num(Prop::Rotate, deg);
      o.sort(po("rotate")), o.group = TgRotate, o.count = 1;
      return true;
    }
    case RSkew:
    case RSkewX:
    case RSkewY: {
      f32 deg;
      u16 id;
      Str fb;
      if (!c.negative && css_var_value(c, &id, &fb)) {
        if (r != RSkewY) css_var_decl(o, Prop::UtilitySkewX, id, fb);
        if (r != RSkewX) css_var_decl(o, Prop::UtilitySkewY, id, fb);
      } else {
        if (!angle_value(c, &deg)) return false;
        if (r != RSkewY) o.num(Prop::UtilitySkewX, deg);
        if (r != RSkewX) o.num(Prop::UtilitySkewY, deg);
      }
      o.kw(Prop::Transform, KwComposed).kind = DeclKind::Composed;
      o.sort(po("--iw-skew-x")), o.sort(po("transform"));
      o.group = r == RSkew ? TgSkew : r == RSkewX ? TgSkewX : TgSkewY;
      o.count = 3;
      return true;
    }
    case ROrigin: {
      if (c.negative || !c.modifier.empty()) return false;
      LenVal x, y;
      x.len.pct = 50, y.len.pct = 50;
      Str v = c.arbitrary ? trim(c.arb) : c.value;
      struct {
        const char* name;
        f32 x, y;
      } named[] = {{"center", 50, 50}, {"top", 50, 0}, {"top-right", 100, 0}, {"right", 100, 50},
                   {"bottom-right", 100, 100}, {"bottom", 50, 100}, {"bottom-left", 0, 100}, {"left", 0, 50},
                   {"top-left", 0, 0}};
      bool found = false;
      if (!c.arbitrary)
        for (auto& n : named)
          if (v == cstr(n.name)) {
            x.len = lin_pct(n.x), y.len = lin_pct(n.y);
            found = true;
          }
      if (!found) {
        if (!c.arbitrary) return false;
        Str parts[3];
        u32 n = segment(v, ' ', parts, 3);
        auto axis = [](Str s, LenVal* out, bool horizontal) {
          s = trim(s);
          *out = {};
          if (s == "center") return (out->len.pct = 50), true;
          if (s == (horizontal ? Str("left") : Str("top"))) return (out->len = lin_pct(0)), true;
          if (s == (horizontal ? Str("right") : Str("bottom"))) return (out->len.pct = 100), true;
          return parse_length(s, out);
        };
        if (n == 1 && starts_with(v, "var(")) {
          // origin-(--ui-...-transform-origin): a two-value position in a variable.
          LenVal lv;
          if (!parse_length(v, &lv)) return false;
          o.len(Prop::TransformOriginX, lv);
          o.decls[o.n - 1].flags = 1;  // the variable holds "x y"
          o.len(Prop::TransformOriginY, lv);
          o.decls[o.n - 1].flags = 1;
          o.sort(po("transform-origin")), o.group = TgTransformOrigin, o.count = 1;
          return true;
        }
        if (n == 1) {
          Str s = trim(parts[0]);
          if (s == "top" || s == "bottom") {
            if (!axis(s, &y, false)) return false;
          } else if (!axis(s, &x, true)) {
            return false;
          }
        } else if (n >= 2) {
          Str a = trim(parts[0]), b = trim(parts[1]);
          if (a == "top" || a == "bottom" || b == "left" || b == "right") swap(a, b);
          if (!axis(a, &x, true) || !axis(b, &y, false)) return false;
        }
      }
      o.len(Prop::TransformOriginX, x), o.len(Prop::TransformOriginY, y);
      o.sort(po("transform-origin")), o.group = TgTransformOrigin, o.count = 1;
      return true;
    }
    default:
      return false;
  }
}

// animation presets parameters: fade, zoom, spin, slide, animation-duration, repeat, direction, fill-mode.
bool animate_params(Root r, const Cand& c, Out& o) {
  o.group = TgNone;
  o.count = 1;
  if (!c.modifier.empty() && c.fraction.empty()) return false;
  switch (r) {
    case RFadeIn:
    case RFadeOut: {
      Prop p = r == RFadeIn ? Prop::UtilityEnterOpacity : Prop::UtilityExitOpacity;
      if (c.negative) return false;
      if (c.value.empty() && !c.arbitrary) return o.num(p, 0), true;
      f32 f;
      if (!percent_factor(c, &f)) return false;
      o.num(p, f);
      return true;
    }
    case RZoomIn:
    case RZoomOut: {
      Prop p = r == RZoomIn ? Prop::UtilityEnterScale : Prop::UtilityExitScale;
      if (c.value.empty() && !c.arbitrary) return !c.negative && (o.num(p, 0), true);
      f32 f;
      if (!percent_factor(c, &f)) return false;
      o.num(p, f);
      return true;
    }
    case RSpinIn:
    case RSpinOut: {
      Prop p = r == RSpinIn ? Prop::UtilityEnterRotate : Prop::UtilityExitRotate;
      if (c.value.empty() && !c.arbitrary) return o.num(p, c.negative ? -30.f : 30.f), true;
      f32 deg;
      if (!angle_value(c, &deg)) return false;
      o.num(p, deg);
      return true;
    }
    case RAnimationDuration: {
      u16 id;
      Str fb;
      if (css_var_value(c, &id, &fb)) {  // animation-duration-(--x): a time the cascade reads at use
        css_var_decl(o, Prop::UtilityAnimationDuration, id, fb), css_var_decl(o, Prop::AnimationDuration, id, fb);
        return true;
      }
      f32 ms;
      if (!time_value(c, &ms)) return false;
      o.num(Prop::UtilityAnimationDuration, ms), o.num(Prop::AnimationDuration, ms);
      return true;
    }
    case RRepeat: {
      f32 n;
      if (c.value == "infinite") n = 0;
      else {
        i32 i;
        if (!int_value(c, &i) || i < 0) return false;
        n = (f32)i;
        if (n == 0) return o.ignored = true;  // repeat-0: not representable (0 means infinite here)
      }
      o.num(Prop::UtilityAnimationIterations, n), o.num(Prop::AnimationIterations, n);
      return true;
    }
    case RDirection:
    case RFillMode: {
      // direction-* (normal, reverse, alternate, alternate-reverse) and fill-mode-* (none,
      // forwards, backwards, both): animation-direction / -fill-mode and their --iw-* variables.
      static const char* const kDirections[] = {"normal", "reverse", "alternate", "alternate-reverse"};
      static const char* const kFills[] = {"none", "forwards", "backwards", "both"};
      bool dir = r == RDirection;
      if (c.negative || (!c.value.len() && !c.arbitrary)) return false;
      Str v = c.arbitrary ? trim(c.arb) : c.value;
      i32 k = v == "initial" ? 0 : -1;
      for (u32 i = 0; i < 4 && k < 0; i++)
        if (v == cstr(dir ? kDirections[i] : kFills[i])) k = (i32)i;
      if (k < 0) return false;
      o.kw(dir ? Prop::UtilityAnimationDirection : Prop::UtilityAnimationFill, (u8)k);
      o.kw(dir ? Prop::AnimationDirection : Prop::AnimationFill, (u8)k);
      return true;
    }
    default:
      break;
  }
  // slide-in-from-* / slide-out-to-*
  bool enter = r <= RSlideInFromEnd;
  u32 side = (u32)(r - (enter ? RSlideInFromTop : RSlideOutToTop));  // top bottom left right start end
  bool vertical = side < 2;
  f32 sign = (side == 0 || side == 2 || side == 4) ? -1.f : 1.f;
  LenVal v;
  if (c.value.empty() && !c.arbitrary) {
    v.len.pct = 100;
  } else if (!c.fraction.empty()) {
    if (!spacing_value(c, kAllowFraction, &v)) return false;
  } else if (c.arbitrary) {
    if (!parse_length(c.arb, &v)) return false;
  } else if (c.value == "full") {
    v.len.pct = 100;
  } else {
    f64 n;
    if (!is_positive_integer(c.value)) {
      // --percentage-* theme values (slide-in-from-top-50 is a spacing value, 0..100 named as percentages
      // only for the translate keys); anything else is invalid.
      return false;
    }
    parse_number(c.value, &n);
    v.len.px = (f32)(n * kSpacingPx);
  }
  if (c.negative) sign = -sign;
  if (sign < 0) v = negate(v);
  Prop p = enter ? (vertical ? Prop::UtilityEnterTranslateY : Prop::UtilityEnterTranslateX)
                 : (vertical ? Prop::UtilityExitTranslateY : Prop::UtilityExitTranslateX);
  o.len(p, v);
  return true;
}

// list-style-type keywords (lower-latin and upper-latin are the alpha styles). Returns false for
// other values (strings, unknown counter styles).
bool list_style_keyword(Str v, ListStyleType* out) {
  struct {
    const char* n;
    ListStyleType t;
  } types[] = {{"none", ListStyleType::None}, {"disc", ListStyleType::Disc}, {"circle", ListStyleType::Circle},
               {"square", ListStyleType::Square}, {"decimal", ListStyleType::Decimal},
               {"decimal-leading-zero", ListStyleType::DecimalLeadingZero}, {"lower-roman", ListStyleType::LowerRoman},
               {"upper-roman", ListStyleType::UpperRoman}, {"lower-alpha", ListStyleType::LowerAlpha},
               {"lower-latin", ListStyleType::LowerAlpha}, {"upper-alpha", ListStyleType::UpperAlpha},
               {"upper-latin", ListStyleType::UpperAlpha}, {"lower-greek", ListStyleType::LowerGreek},
               {"disclosure-open", ListStyleType::DisclosureOpen}, {"disclosure-closed", ListStyleType::DisclosureClosed}};
  for (auto& t : types)
    if (v == cstr(t.n)) return (*out = t.t), true;
  return false;
}

bool misc(Root r, const Cand& c, Out& o) {
  switch (r) {
    case RZ: {
      o.sort(po("z-index")), o.group = TgZ, o.count = 1;
      if (c.value == "auto" && !c.negative) return o.kw(Prop::ZIndex, 1), true;  // kw 1: auto
      if (const Expr* e = var_value(c)) return o.add(Prop::ZIndex, DeclKind::Expr).expr = e, true;
      i32 n;
      if (!int_value(c, &n)) return false;
      o.add(Prop::ZIndex, DeclKind::Number).num = (f32)n;
      return true;
    }
    case ROrderR: {
      o.sort(po("order")), o.group = TgOrder, o.count = 1;
      if (c.negative && (c.value == "first" || c.value == "last" || c.value == "none")) return false;
      if (c.value == "first") return o.num(Prop::Order, -9999), true;
      if (c.value == "last") return o.num(Prop::Order, 9999), true;
      if (c.value == "none") return o.num(Prop::Order, 0), true;
      if (const Expr* e = var_value(c)) return o.add(Prop::Order, DeclKind::Expr).expr = e, true;
      i32 n;
      if (!int_value(c, &n)) return false;
      o.num(Prop::Order, (f32)n);
      return true;
    }
    case RAspect: {
      if (c.negative) return false;
      o.sort(po("aspect-ratio")), o.group = TgAspect, o.count = 1;
      if (c.value == "auto" && c.modifier.empty()) return o.num(Prop::AspectRatio, 0), true;
      if (c.value == "square" && c.modifier.empty()) return o.num(Prop::AspectRatio, 1), true;
      if (c.value == "video" && c.modifier.empty()) return o.num(Prop::AspectRatio, 16.f / 9), true;
      u16 id;
      Str fb;
      if (css_var_value(c, &id, &fb)) return css_var_decl(o, Prop::AspectRatio, id, fb), true;
      f64 a, b;
      if (!c.fraction.empty()) {
        Str parts[2];
        segment(c.fraction, '/', parts, 2);
        if (!is_quarter_multiple(parts[0], &a) || !is_quarter_multiple(parts[1], &b) || b == 0) return false;
        return o.num(Prop::AspectRatio, (f32)(a / b)), true;
      }
      if (c.arbitrary) {
        Str parts[2];
        u32 n = segment(c.arb, '/', parts, 2);
        if (!parse_number(parts[0], &a)) return false;
        b = 1;
        if (n == 2 && (!parse_number(parts[1], &b) || b == 0)) return false;
        return o.num(Prop::AspectRatio, (f32)(a / b)), true;
      }
      return false;
    }
    case RObject: {
      // object-fit keywords, then object-position: named positions and arbitrary values.
      if (c.negative || !c.modifier.empty()) return false;
      if (!c.arbitrary) {
        struct {
          const char* name;
          ObjectFit fit;
        } fits[] = {{"contain", ObjectFit::Contain}, {"cover", ObjectFit::Cover}, {"fill", ObjectFit::Fill},
                    {"none", ObjectFit::None}, {"scale-down", ObjectFit::ScaleDown}};
        for (auto& f : fits)
          if (c.value == cstr(f.name)) {
            o.kw(Prop::ObjectFit, (u8)f.fit);
            o.sort(po("object-fit")), o.group = TgObjectFit, o.count = 1;
            return true;
          }
      }
      LenVal x, y;
      x.len.pct = 50, y.len.pct = 50;
      if (!c.arbitrary) {
        // Accept both axis orders, e.g. object-left-top and object-top-left.
        struct {
          const char* name;
          f32 x, y;
        } named[] = {{"center", 50, 50},     {"top", 50, 0},          {"bottom", 50, 100},      {"left", 0, 50},
                     {"right", 100, 50},     {"left-top", 0, 0},      {"top-left", 0, 0},       {"right-top", 100, 0},
                     {"top-right", 100, 0},  {"left-bottom", 0, 100}, {"bottom-left", 0, 100}, {"right-bottom", 100, 100},
                     {"bottom-right", 100, 100}};
        bool found = false;
        for (auto& n : named)
          if (c.value == cstr(n.name)) x.len = lin_pct(n.x), y.len = lin_pct(n.y), found = true;
        if (!found) return false;
      } else {
        auto axis = [](Str s, LenVal* out, bool horizontal) {
          s = trim(s);
          *out = {};
          if (s == "center") return (out->len.pct = 50), true;
          if (s == (horizontal ? Str("left") : Str("top"))) return (out->len = lin_pct(0)), true;
          if (s == (horizontal ? Str("right") : Str("bottom"))) return (out->len.pct = 100), true;
          return parse_length(s, out);
        };
        Str parts[3];
        u32 n = segment(trim(c.arb), ' ', parts, 3);
        if (n == 1) {
          Str s = trim(parts[0]);
          if (s == "top" || s == "bottom") {
            if (!axis(s, &y, false)) return false;
          } else if (!axis(s, &x, true)) {
            return false;
          }
        } else if (n == 2) {
          Str a = trim(parts[0]), b = trim(parts[1]);
          if (a == "top" || a == "bottom" || b == "left" || b == "right") swap(a, b);
          if (!axis(a, &x, true) || !axis(b, &y, false)) return false;
        } else {
          return false;
        }
      }
      o.len(Prop::ObjectPositionX, x), o.len(Prop::ObjectPositionY, y);
      o.sort(po("object-position")), o.group = TgObjectPosition, o.count = 1;
      return true;
    }
    case RCursor: {
      // Named cursors are static utilities; arbitrary values map to the closest kind.
      if (!c.arbitrary || c.negative) return false;
      o.kw(Prop::Cursor, (u8)CursorKind::Auto), o.sort(po("cursor")), o.group = TgCursor, o.count = 1;
      return true;
    }
    case RContent: {
      if (c.negative || !c.modifier.empty()) return false;
      o.sort(po("content")), o.group = TgContent, o.count = 1;
      if (c.value == "none") {
        o.add(Prop::Content, DeclKind::Keyword).kw = KwNone;
        return true;
      }
      if (!c.arbitrary) return false;
      Str v = trim(c.arb);
      Decl& d = o.add(Prop::Content, DeclKind::Text);
      if (v.len() >= 2 && (v[0] == '\'' || v[0] == '"') && v[v.len() - 1] == v[0]) d.text = cls_str(sub(v, 1, v.len() - 2));
      else d.text = cls_str(v);
      return true;
    }
    case RList: {
      // list-[upper-roman]: counter style keywords (list-disc, list-decimal, list-none are static).
      // Strings and variables are valid utility values but not modeled: accepted, ignored.
      if (c.negative || !c.modifier.empty()) return false;
      o.sort(po("list-style-type")), o.group = TgListStyleType, o.count = 1;
      u16 id;
      Str fb;
      if (css_var_value(c, &id, &fb)) return o.ignored = true, true;
      if (!c.arbitrary) return false;
      ListStyleType t;
      if (!list_style_keyword(trim(c.arb), &t)) return o.ignored = true, true;
      o.kw(Prop::ListStyleType, (u8)t);
      return true;
    }
    case RBorderSpacing: case RBorderSpacingX: case RBorderSpacingY: {
      // Changing one axis preserves the other inherited spacing.
      LenVal v;
      if (!spacing_value(c, kAllowPx, &v) || v.expr) return false;
      if (r != RBorderSpacingY) o.len(Prop::BorderSpacingX, v);
      if (r != RBorderSpacingX) o.len(Prop::BorderSpacingY, v);
      o.sort(po("border-spacing"));
      o.group = r == RBorderSpacing ? TgBorderSpacing : r == RBorderSpacingX ? TgBorderSpacingX : TgBorderSpacingY;
      o.count = 1;
      return true;
    }
    case RContainer: {
      if (c.negative) return false;
      u8 kind = KwComposed;  // inline-size
      if (c.value == "normal") kind = KwNone;
      else if (c.value == "size") kind = KwSize;
      else if (!c.value.empty() || c.arbitrary) return false;
      o.kw(Prop::ContainerType, kind).text = cls_str(c.modifier);
      o.sort(po("container-type"));
      o.group = TgContainerType;
      o.count = c.modifier.empty() ? 1 : 2;
      o.container = kind != KwNone;
      o.container_name = c.modifier;
      return true;
    }
    default:
      return false;
  }
}

// [property:value]: custom properties and a few standard properties.
bool arbitrary_property(Str prop, Str value, Str modifier, Out& o) {
  if (starts_with(prop, "--")) {
    u16 id = var_id(prop);
    Decl& d = o.add(Prop::Custom, DeclKind::Text);
    d.var = id;
    d.text = cls_str(trim(value));
    o.group = (u16)(kTgArbitrary | (id & 0x7FFF));
    o.count = 1;
    return true;
  }
  o.group = (u16)(kTgArbitrary | (utility_property_order(prop) & 0x7FFF));
  u16 order = utility_property_order(prop);
  if (order != kNoOrder) o.sort(order);
  o.count = 1;
  value = trim(value);
  if (prop == "background-repeat") {
    const char* names[] = {"repeat", "no-repeat", "repeat-x", "repeat-y", "space", "round"};
    for (u8 i = 0; i < IW_COUNT(names); i++)
      if (value == cstr(names[i]) && modifier.empty()) return o.kw(Prop::BackgroundRepeat, i), true;
    return false;
  }
  if (prop == "font-weight") {
    if (value == "bolder" || value == "lighter") return o.kw(Prop::FontWeight, value == "bolder" ? KwBolder : KwLighter), true;
    f64 w;
    if (!parse_number(value, &w)) return false;
    return o.num(Prop::FontWeight, (f32)w), true;
  }
  struct {
    const char* name;
    Prop p;
  } colors[] = {{"color", Prop::Color}, {"background-color", Prop::BackgroundColor}, {"border-color", Prop::BorderTopColor},
                {"outline-color", Prop::OutlineColor}, {"fill", Prop::Fill}, {"stroke", Prop::Stroke},
                {"caret-color", Prop::CaretColor}, {"accent-color", Prop::AccentColor}};
  for (auto& k : colors) {
    if (prop != cstr(k.name)) continue;
    ColorVal col;
    if (!parse_color_value(value, &col)) return false;
    if (!modifier.empty() && !apply_alpha_modifier(modifier, &col)) return false;
    if (k.p == Prop::BorderTopColor)
      for (u32 s = 0; s < 4; s++) o.color((Prop)((u32)Prop::BorderTopColor + s), col);
    else o.color(k.p, col);
    return true;
  }
  struct {
    const char* name;
    Prop p;
  } lens[] = {{"width", Prop::Width}, {"height", Prop::Height}, {"min-width", Prop::MinWidth},
              {"min-height", Prop::MinHeight}, {"max-width", Prop::MaxWidth}, {"max-height", Prop::MaxHeight},
              {"top", Prop::InsetTop}, {"right", Prop::InsetRight}, {"bottom", Prop::InsetBottom},
              {"left", Prop::InsetLeft}, {"font-size", Prop::FontSize}, {"letter-spacing", Prop::LetterSpacing},
              {"flex-basis", Prop::FlexBasis}};
  for (auto& k : lens) {
    if (prop != cstr(k.name)) continue;
    LenVal v;
    if (!parse_length(value, &v)) return false;
    o.len(k.p, v);
    return true;
  }
  if (prop == "display") {
    struct {
      const char* n;
      Display d;
    } ds[] = {{"block", Display::Block}, {"flex", Display::Flex}, {"grid", Display::Grid}, {"inline", Display::Inline},
              {"inline-block", Display::InlineBlock}, {"inline-flex", Display::InlineFlex},
              {"inline-grid", Display::InlineGrid}, {"contents", Display::Contents}, {"none", Display::None}};
    for (auto& d : ds)
      if (value == cstr(d.n)) return o.kw(Prop::Display, (u8)d.d), true;
    struct {
      const char* n;
      Display d;
    } tables[] = {{"table", Display::Table}, {"inline-table", Display::InlineTable},
                  {"table-row-group", Display::TableRowGroup}, {"table-header-group", Display::TableHeaderGroup},
                  {"table-footer-group", Display::TableFooterGroup}, {"table-row", Display::TableRow},
                  {"table-cell", Display::TableCell}, {"table-caption", Display::TableCaption},
                  {"table-column", Display::TableColumn}, {"table-column-group", Display::TableColumnGroup}};
    for (auto& d : tables)
      if (value == cstr(d.n)) return o.kw(Prop::Display, (u8)d.d), true;
    if (value == "list-item") return o.kw(Prop::Display, (u8)Display::Block | KwListItem), true;
    return false;
  }
  if (prop == "vertical-align") {
    if (value == "inherit") return o.add(Prop::VerticalAlign, DeclKind::Inherit), true;
    struct {
      const char* n;
      VerticalAlign v;
    } vs[] = {{"baseline", VerticalAlign::Baseline}, {"top", VerticalAlign::Top}, {"middle", VerticalAlign::Middle},
              {"bottom", VerticalAlign::Bottom}, {"text-top", VerticalAlign::TextTop},
              {"text-bottom", VerticalAlign::TextBottom}, {"sub", VerticalAlign::Sub}, {"super", VerticalAlign::Super}};
    for (auto& v : vs)
      if (value == cstr(v.n)) return o.kw(Prop::VerticalAlign, (u8)v.v), true;
    return o.ignored = true, true;  // lengths and percentages: not modeled
  }
  if (prop == "table-layout") {
    if (value != "auto" && value != "fixed") return false;
    return o.kw(Prop::TableLayout, value == "fixed"), true;
  }
  if (prop == "border-collapse") {
    if (value != "collapse" && value != "separate") return false;
    return o.kw(Prop::BorderCollapse, value == "collapse"), true;
  }
  if (prop == "caption-side") {
    if (value != "top" && value != "bottom") return false;
    return o.kw(Prop::CaptionSide, value == "bottom"), true;
  }
  if (prop == "border-spacing") {
    // One length for both axes, or horizontal then vertical.
    Str parts[2];
    u32 n = segment(value, '_', parts, 2);
    if (n == 1) n = segment(value, ' ', parts, 2);
    LenVal x, y;
    if (n < 1 || n > 2 || !parse_length(trim(parts[0]), &x) || x.expr) return false;
    y = x;
    if (n == 2 && (!parse_length(trim(parts[1]), &y) || y.expr)) return false;
    return o.len(Prop::BorderSpacingX, x), o.len(Prop::BorderSpacingY, y), true;
  }
  if (prop == "list-style-type") {
    ListStyleType t;
    if (!list_style_keyword(value, &t)) return o.ignored = true, true;  // strings, other counter styles
    return o.kw(Prop::ListStyleType, (u8)t), true;
  }
  if (prop == "list-style-position") {
    if (value != "inside" && value != "outside") return false;
    return o.kw(Prop::ListStylePosition, value == "inside" ? 1 : 0), true;
  }
  if (prop == "list-style") {
    // The shorthand: a type, a position and an image in any order, the omitted ones initial (disc,
    // outside). A lone none is the type (and the image); images are not modeled.
    ListStyleType type = ListStyleType::Disc;
    u8 inside = 0;
    Str parts[4];
    u32 n = segment(value, '_', parts, 4);
    if (n == 1) n = segment(value, ' ', parts, 4);
    for (u32 i = 0; i < n; i++) {
      Str p = trim(parts[i]);
      if (p.empty()) continue;
      if (p == "inside" || p == "outside") inside = p == "inside";
      else if (!list_style_keyword(p, &type) && !starts_with(p, "url(")) return o.ignored = true, true;
    }
    return o.kw(Prop::ListStyleType, (u8)type), o.kw(Prop::ListStylePosition, inside), true;
  }
  if (prop == "opacity") {
    f64 v;
    Num n;
    if (parse_num(value, &n) && n.unit == "%") return o.num(Prop::Opacity, (f32)(n.v / 100)), true;
    if (!parse_number(value, &v)) return false;
    return o.num(Prop::Opacity, (f32)v), true;
  }
  if (prop == "white-space") {
    struct {
      const char* n;
      u8 collapse, nowrap;
    } ws[] = {{"normal", 0, 0}, {"nowrap", 0, 1}, {"pre", 1, 1}, {"pre-line", 2, 0}, {"pre-wrap", 1, 0},
              {"break-spaces", 3, 0}};
    for (auto& w : ws)
      if (value == cstr(w.n)) return o.kw(Prop::WhiteSpaceCollapse, w.collapse), o.kw(Prop::TextWrapMode, w.nowrap), true;
    return false;
  }
  if (prop == "container-type") {
    u8 kind = value == "inline-size" ? KwComposed : value == "size" ? KwSize : KwNone;
    o.kw(Prop::ContainerType, kind);
    o.container = kind != KwNone;
    return true;
  }
  // Anything else is valid CSS we do not model.
  o.ignored = true;
  return true;
}

// Compiles the utility part of a class token. Returns false for unknown utilities.
bool compile_utility(Cand& c, Out& o) {
  Str base = c.base;
  if (base.empty()) return false;
  // Arbitrary property: [prop:value] with an optional /modifier.
  if (base[0] == '[') {
    Str parts[2];
    u32 n = segment(base, '/', parts, 2);
    if (n > 2) return false;
    Str body = parts[0];
    if (body.len() < 3 || body[body.len() - 1] != ']') return false;
    body = sub(body, 1, body.len() - 2);
    if (!(body[0] == '-' || (body[0] >= 'a' && body[0] <= 'z'))) return false;
    isize colon = find(body, ':');
    if (colon <= 0 || (usize)colon == body.len() - 1) return false;
    Str value = decode_arbitrary(sub(body, (usize)colon + 1));
    return arbitrary_property(sub(body, 0, (usize)colon), value, n == 2 ? parts[1] : Str(), o);
  }
  if (base[0] == '-' && base.len() > 1 && base[1] != '-') {
    c.negative = true;
    base = sub(base, 1);
  }
  // Static utilities match the whole name (no arbitrary values).
  if (!c.negative && find(base, '[') < 0 && find(base, '(') < 0 && static_utility(base, o)) return true;
  // Modifier: the last top-level '/'.
  Str parts[3];
  u32 nparts = segment(base, '/', parts, 3);
  if (nparts > 2) return false;
  Str without = parts[0];
  if (nparts == 2) {
    c.modifier = parts[1];
    if (c.modifier.empty()) return false;
  }
  RootTable& rt = roots();
  auto handle = [&](Root r) -> bool {
    switch (r) {
      case RInset: case RInsetX: case RInsetY: case RInsetS: case RInsetE: case RStart: case REnd:
      case RTop: case RRight: case RBottom: case RLeft:
        return inset_family(r, c, o);
      case RP: case RPx: case RPy: case RPs: case RPe: case RPt: case RPr: case RPb: case RPl:
      case RM: case RMx: case RMy: case RMs: case RMe: case RMt: case RMr: case RMb: case RMl:
        return padding_margin(r, c, o);
      case RW: case RH: case RSize: case RMinW: case RMinH: case RMaxW: case RMaxH:
        return sizing(r, c, o);
      case RCol: case RColSpan: case RColStart: case RColEnd: case RRow: case RRowSpan: case RRowStart: case RRowEnd:
        return grid_lines(r, c, o);
      case RGridCols: case RGridRows:
        return grid_template(r, c, o);
      case RAutoCols: case RAutoRows:
        return grid_auto(r, c, o);
      case RGap: case RGapX: case RGapY:
        return gap_family(r, c, o);
      case RSpaceX: case RSpaceY: case RSpaceXReverse: case RSpaceYReverse:
        return space_family(r, c, o);
      case RFlexR: case RBasis: case RGrow: case RShrink: case RFlexGrow: case RFlexShrink:
        return flex_family(r, c, o);
      case RFont: case RText: case RTracking: case RLeading: case RDecoration: case RUnderlineOffset: case RLineClamp:
        return typography(r, c, o);
      case RBg: case RFill: case RStroke: case RAccent: case RCaret: case RPlaceholder:
        return simple_color(r, c, o);
      case RBgSize: case RBgPosition:
        return c.arbitrary && background_layout(r == RBgSize, c.arb, o);
      case RBgLinear: case RBgRadial: case RBgConic: case RFrom: case RVia: case RTo:
        return gradient_family(r, c, o);
      case RBorder: case RBorderX: case RBorderY: case RBorderS: case RBorderE: case RBorderT: case RBorderR:
      case RBorderB: case RBorderL:
        return border_family(r, c, o);
      case RDivideX: case RDivideY: case RDivide: case RDivideXReverse: case RDivideYReverse:
        return divide_family(r, c, o);
      case RRounded: case RRoundedS: case RRoundedE: case RRoundedT: case RRoundedR: case RRoundedB: case RRoundedL:
      case RRoundedSs: case RRoundedSe: case RRoundedEe: case RRoundedEs: case RRoundedTl: case RRoundedTr:
      case RRoundedBr: case RRoundedBl:
        return rounded_family(r, c, o);
      case ROutline: case ROutlineOffset: case RRing: case RRingOffset: case RInsetRing: case RShadow:
      case RInsetShadow: case ROpacity: case RBlur: case RBackdropBlur:
        return effects(r, c, o);
      case RTransition: case RDuration: case RDelay: case REase: case RAnimate: case RTranslate: case RTranslateX:
      case RTranslateY: case RScale: case RScaleX: case RScaleY: case RRotate: case RSkew: case RSkewX: case RSkewY:
      case ROrigin:
        return motion(r, c, o);
      case RZ: case ROrderR: case RAspect: case RCursor: case RContent: case RContainer: case RObject:
      case RBorderSpacing: case RBorderSpacingX: case RBorderSpacingY: case RList:
        return misc(r, c, o);
      case RScrollbarThumb: case RScrollbarTrack: case RScrollbarCorner: case RScrollbarW: case RScrollbarH:
      case RScrollbarSize: case RScrollbarThumbRounded: case RScrollbarTrackRounded: case RScrollbarP:
      case RScrollbarPx: case RScrollbarPy: case RScrollbarPt: case RScrollbarPr: case RScrollbarPb: case RScrollbarPl:
      case RScrollbarM: case RScrollbarMx: case RScrollbarMy: case RScrollbarMt: case RScrollbarMr: case RScrollbarMb:
      case RScrollbarMl: case RScrollbarThumbMin: case RScrollbarDuration: case RScrollbarDelay:
        return scrollbar_family(r, c, o);
      case RIgnored:
        o.ignored = true;
        return true;
      default:
        return animate_params(r, c, o);
    }
  };
  auto try_root = [&](Str root, Str value) -> bool {
    u16* id = rt.map.find(root);
    if (!id) return false;
    Cand saved = c;
    c.root = root;
    if (!value.empty() && !parse_cand_value(value, &c)) {
      c = saved;
      return false;
    }
    if (!c.value.empty() && nparts == 2 && is_positive_integer(c.value) && is_positive_integer(c.modifier)) {
      char* f = arena_array<char>(scratch(), c.value.len() + 1 + c.modifier.len());
      memcpy(f, c.value.ptr, c.value.len());
      f[c.value.len()] = '/';
      memcpy(f + c.value.len() + 1, c.modifier.ptr, c.modifier.len());
      c.fraction = Str(f, c.value.len() + 1 + c.modifier.len());
    }
    Out saved_out = o;
    if (handle((Root)*id)) return true;
    o = saved_out;
    c = saved;
    return false;
  };
  // Arbitrary values: the root is everything before "-[" / "-(".
  if (without.len() && (without[without.len() - 1] == ']' || without[without.len() - 1] == ')')) {
    isize at = find(without, without[without.len() - 1] == ']' ? Str("-[") : Str("-("));
    if (at <= 0) return false;
    return try_root(sub(without, 0, (usize)at), sub(without, (usize)at + 1));
  }
  // The whole name (roots with a default value: border, rounded, shadow, ring, grow...).
  if (try_root(without, {})) return true;
  for (isize i = (isize)without.len() - 1; i > 0; i--) {
    if (without[(usize)i] != '-') continue;
    Str value = sub(without, (usize)i + 1);
    if (value.empty()) return false;
    if (try_root(sub(without, 0, (usize)i), value)) return true;
  }
  return false;
}

// ---------------------------------------------------------------------------------------------
// Selectors: specificity packs (a, b, c) as a << 20 | b << 10 | c.

constexpr u32 kSpecB = 1u << 10, kSpecC = 1, kSpecA = 1u << 20;

// Conditions on one element under construction (persisted into the class arena when complete).
// The storage stays uninitialized: building selectors copies these lists a lot, and copies and
// construction touch only the conditions in use.
struct CondList {
  union {
    Cond c[16];
  };
  u32 n = 0;
  CondList() {}
  CondList(const CondList& o) : n(o.n) { memcpy((void*)c, (const void*)o.c, n * sizeof(Cond)); }
  CondList& operator=(const CondList& o) {
    n = o.n;
    memcpy((void*)c, (const void*)o.c, n * sizeof(Cond));
    return *this;
  }
  bool add(const Cond& x) {
    if (n >= IW_COUNT(c)) return false;
    IW_NEW(&c[n++]) Cond(x);
    return true;
  }
};

Compound persist_compound(const CondList& l) { return {cls_copy(l.c, l.n), (u16)l.n}; }

Cond mk_state(u32 bits, bool negate = false) {
  Cond c;
  c.kind = negate ? CondKind::NotState : CondKind::State;
  c.bits = bits;
  return c;
}
Cond mk_never() { return Cond(); }
Cond mk_nth(i32 a, i32 b, bool from_end, bool of_type) {
  Cond c;
  c.kind = CondKind::Nth;
  c.a = a, c.b = b;
  c.op = (u8)((from_end ? 1 : 0) | (of_type ? 2 : 0));
  return c;
}
Cond mk_attr(Str name, AttrOp op, Str value, bool insensitive = false) {
  Cond c;
  c.kind = CondKind::Attr;
  c.name = cls_str(name);
  c.value = cls_str(value);
  c.op = (u8)op;
  c.flags = insensitive ? 1 : 0;
  return c;
}
Cond mk_class(Str name) {
  Cond c;
  c.kind = CondKind::Class;
  c.name = cls_str(name);
  c.bits = class_token_hash(name);
  return c;
}
Cond mk_media(MediaFeature f, f32 v) {
  Cond c;
  c.kind = CondKind::Media;
  c.op = (u8)f;
  c.num = v;
  return c;
}
Cond mk_list(CondKind kind, const SelList* list) {
  Cond c;
  c.kind = kind;
  c.list = list;
  return c;
}

// A selector list of one complex selector of one compound.
const SelList* list_of_compound(const CondList& l) {
  Compound* part = cls_new_array<Compound>(1);
  *part = persist_compound(l);
  Complex* cx = cls_new_array<Complex>(1);
  cx->parts = part;
  cx->count = 1;
  SelList* list = cls_new_array<SelList>(1);
  list->items = cx;
  list->count = 1;
  return list;
}

// `X &`-style relation: the element has an ancestor (or a previous sibling...) matching `ctx`.
Cond mk_relation(const CondList& ctx, Combinator comb) {
  Compound* parts = cls_new_array<Compound>(2);
  parts[0] = persist_compound(ctx);
  Cond self;
  self.kind = CondKind::Self;
  CondList s;
  s.add(self);
  parts[1] = persist_compound(s);
  Combinator* combs = cls_new_array<Combinator>(1);
  combs[0] = comb;
  Complex* cx = cls_new_array<Complex>(1);
  cx->parts = parts;
  cx->combs = combs;
  cx->count = 2;
  SelList* list = cls_new_array<SelList>(1);
  list->items = cx;
  list->count = 1;
  return mk_list(CondKind::Is, list);
}

bool tag_by_name(Str name, Tag* out) {
  struct {
    const char* n;
    Tag t;
  } tags[] = {{"div", Tag::Div}, {"span", Tag::Span}, {"svg", Tag::Icon}, {"img", Tag::Img}, {"button", Tag::Button},
              {"input", Tag::Input}, {"textarea", Tag::TextArea}, {"label", Tag::Label}, {"a", Tag::A},
              {"p", Tag::P}, {"h1", Tag::H1}, {"h2", Tag::H2}, {"h3", Tag::H3}, {"h4", Tag::H4}, {"h5", Tag::H5},
              {"h6", Tag::H6}, {"ul", Tag::Ul}, {"ol", Tag::Ol}, {"li", Tag::Li}, {"nav", Tag::Nav},
              {"header", Tag::Header}, {"footer", Tag::Footer}, {"main", Tag::Main}, {"section", Tag::Section},
              {"aside", Tag::Aside}, {"article", Tag::Article}, {"form", Tag::Form}, {"fieldset", Tag::Fieldset},
              {"legend", Tag::Legend}, {"table", Tag::Table}, {"caption", Tag::Caption}, {"thead", Tag::THead},
              {"tbody", Tag::TBody}, {"tfoot", Tag::TFoot}, {"tr", Tag::Tr}, {"th", Tag::Th}, {"td", Tag::Td},
              {"code", Tag::Code}, {"pre", Tag::Pre}, {"kbd", Tag::Kbd}, {"hr", Tag::Hr}, {"strong", Tag::Strong},
              {"b", Tag::Strong}, {"em", Tag::Em}, {"i", Tag::Em}, {"small", Tag::Small},
              {"blockquote", Tag::Blockquote}, {"dialog", Tag::Dialog}};
  for (auto& t : tags)
    if (eq_nocase(name, cstr(t.n))) return (*out = t.t), true;
  return false;
}

// Pseudo-class name (and argument) to conditions. Returns false when unsupported.
bool pseudo_class_conds(Str name, CondList* out) {
  struct {
    const char* n;
    u32 bits;
    bool negate;
  } states[] = {{"hover", StateHover, false}, {"focus", StateFocus, false}, {"focus-visible", StateFocusVisible, false},
                {"focus-within", StateFocusWithin, false}, {"active", StateActive, false},
                {"disabled", StateDisabled, false}, {"enabled", StateDisabled, true}, {"checked", StateChecked, false},
                {"indeterminate", StateIndeterminate, false}, {"required", StateRequired, false},
                {"optional", StateRequired, true}, {"invalid", StateInvalid, false}, {"valid", StateInvalid, true},
                {"user-invalid", StateInvalid, false}, {"user-valid", StateInvalid, true},
                {"read-only", StateReadOnly, false}, {"read-write", StateReadOnly, true},
                {"placeholder-shown", StatePlaceholderShown, false}, {"open", StateOpen, false},
                {"popover-open", StateOpen, false}};
  for (auto& s : states)
    if (name == cstr(s.n)) return out->add(mk_state(s.bits, s.negate));
  if (name == "first-child") return out->add(mk_nth(0, 1, false, false));
  if (name == "last-child") return out->add(mk_nth(0, 1, true, false));
  if (name == "only-child") return out->add(mk_nth(0, 1, false, false)) && out->add(mk_nth(0, 1, true, false));
  if (name == "first-of-type") return out->add(mk_nth(0, 1, false, true));
  if (name == "last-of-type") return out->add(mk_nth(0, 1, true, true));
  if (name == "only-of-type") return out->add(mk_nth(0, 1, false, true)) && out->add(mk_nth(0, 1, true, true));
  if (name == "empty") {
    Cond c;
    c.kind = CondKind::Empty;
    return out->add(c);
  }
  return false;
}

// An+B (odd, even, 3, 2n+1, -n+3).
bool parse_nth(Str s, i32* a, i32* b) {
  s = trim(s);
  if (s == "odd") return (*a = 2, *b = 1), true;
  if (s == "even") return (*a = 2, *b = 0), true;
  isize n = find(s, 'n');
  if (n < 0) {
    f64 v;
    if (!parse_number(s, &v)) return false;
    *a = 0, *b = clamp_i32(v);
    return true;
  }
  Str as = trim(sub(s, 0, (usize)n)), bs = trim(sub(s, (usize)n + 1));
  if (as.empty() || as == "+") *a = 1;
  else if (as == "-") *a = -1;
  else {
    f64 v;
    if (!parse_number(as, &v)) return false;
    *a = clamp_i32(v);
  }
  *b = 0;
  if (!bs.empty()) {
    char sign = bs[0];
    if (sign != '+' && sign != '-') return false;
    f64 v;
    if (!parse_number(trim(sub(bs, 1)), &v)) return false;
    *b = clamp_i32(sign == '-' ? -v : v);
  }
  return true;
}

u32 spec_max(u32 a, u32 b) { return a > b ? a : b; }

// CSS selector parser for arbitrary variants ([&_svg], [&>[role=checkbox]], [[data-side=left]_&]...).
struct SelParser {
  Str s;
  usize i = 0;
  bool ok = true;
  bool saw_self = false;
  Pseudo pseudo = Pseudo::None;
  u8 pseudo_remap = 0;  // 1 placeholder, 2 selection

  void ws() {
    while (i < s.len() && is_space(s[i])) i++;
  }
  bool at_end() { return i >= s.len(); }
  char peek() { return i < s.len() ? s[i] : 0; }

  Str ident() {
    usize start = i;
    String buf;
    bool escaped = false;
    while (i < s.len()) {
      char c = s[i];
      if (c == '\\' && i + 1 < s.len()) {
        escaped = true;
        i += 2;
        continue;
      }
      if (is_alpha(c) || is_digit(c) || c == '-' || c == '_' || (u8)c >= 0x80) {
        i++;
        continue;
      }
      break;
    }
    Str raw = sub(s, start, i - start);
    if (!escaped) return raw;
    for (usize k = 0; k < raw.len(); k++) {
      if (raw[k] == '\\' && k + 1 < raw.len()) k++;
      buf.append(raw[k]);
    }
    return cls_str(buf.str());
  }

  // Argument text up to the matching ')'.
  Str paren_args() {
    usize start = i;
    i32 depth = 1;
    while (i < s.len()) {
      char c = s[i];
      if (c == '(') depth++;
      else if (c == ')' && --depth == 0) break;
      i++;
    }
    if (i >= s.len()) {
      ok = false;
      return {};
    }
    Str args = sub(s, start, i - start);
    i++;  // ')'
    return args;
  }

  const SelList* nested(Str text, bool relative, u32* spec) {
    SelParser p{text};
    const SelList* l = p.list(relative, spec);
    if (!p.ok || p.pseudo != Pseudo::None || p.pseudo_remap) ok = false;
    if (p.saw_self) saw_self = true;
    return l;
  }

  bool compound(CondList* out, u32* spec) {
    bool any = false;
    for (;;) {
      char c = peek();
      if (c == '&') {
        i++;
        Cond self;
        self.kind = CondKind::Self;
        out->add(self);
        saw_self = true;
        any = true;
      } else if (c == '*') {
        i++;
        any = true;
      } else if (is_alpha(c)) {
        Str name = ident();
        Tag t;
        if (!tag_by_name(name, &t)) out->add(mk_never());
        else {
          Cond tc;
          tc.kind = CondKind::Tag;
          tc.tag = t;
          out->add(tc);
        }
        *spec += kSpecC;
        any = true;
      } else if (c == '.') {
        i++;
        Str name = ident();
        if (name.empty()) return ok = false;
        out->add(mk_class(name));
        *spec += kSpecB;
        any = true;
      } else if (c == '#') {
        i++;
        Str name = ident();
        out->add(mk_attr("id", AttrOp::Equals, name));
        *spec += kSpecA;
        any = true;
      } else if (c == '[') {
        i++;
        ws();
        Str name = ident();
        ws();
        AttrOp op = AttrOp::Exists;
        Str value;
        bool insensitive = false;
        if (peek() != ']') {
          char o = peek();
          if (o == '=') op = AttrOp::Equals, i++;
          else if (i + 1 < s.len() && s[i + 1] == '=') {
            switch (o) {
              case '~': op = AttrOp::Includes; break;
              case '|': op = AttrOp::DashMatch; break;
              case '^': op = AttrOp::Prefix; break;
              case '$': op = AttrOp::Suffix; break;
              case '*': op = AttrOp::Substring; break;
              default: return ok = false;
            }
            i += 2;
          } else {
            return ok = false;
          }
          ws();
          if (peek() == '"' || peek() == '\'') {
            char q = s[i++];
            usize start = i;
            while (i < s.len() && s[i] != q) i++;
            value = sub(s, start, i - start);
            if (i >= s.len()) return ok = false;
            i++;
          } else {
            usize start = i;
            while (i < s.len() && s[i] != ']' && !is_space(s[i])) i++;
            value = sub(s, start, i - start);
          }
          ws();
          if (peek() == 'i' || peek() == 'I') insensitive = true, i++;
          else if (peek() == 's' || peek() == 'S') i++;
          ws();
        }
        if (peek() != ']' || name.empty()) return ok = false;
        i++;
        out->add(mk_attr(name, op, value, insensitive));
        *spec += kSpecB;
        any = true;
      } else if (c == ':') {
        i++;
        if (peek() == ':') {
          i++;
          Str name = ident();
          if (name == "placeholder") pseudo_remap = 1;
          else if (name == "selection") pseudo_remap = 2;
          else if (name == "before") pseudo = Pseudo::Before;
          else if (name == "after") pseudo = Pseudo::After;
          else if (name == "marker") pseudo = Pseudo::Marker;
          else out->add(mk_never());
          *spec += kSpecC;
          any = true;
          continue;
        }
        Str name = ident();
        Str args;
        bool has_args = false;
        if (peek() == '(') {
          i++;
          args = paren_args();
          has_args = true;
        }
        if (!ok) return false;
        if (name == "before" || name == "after") {  // legacy single-colon pseudo-elements
          pseudo = name == "before" ? Pseudo::Before : Pseudo::After;
          *spec += kSpecC;
        } else if (has_args && (name == "is" || name == "where" || name == "matches")) {
          u32 inner = 0;
          const SelList* l = nested(args, false, &inner);
          out->add(mk_list(CondKind::Is, l));
          if (name != "where") *spec += inner;
        } else if (has_args && name == "not") {
          u32 inner = 0;
          const SelList* l = nested(args, false, &inner);
          out->add(mk_list(CondKind::Not, l));
          *spec += inner;
        } else if (has_args && name == "has") {
          u32 inner = 0;
          const SelList* l = nested(args, true, &inner);
          out->add(mk_list(CondKind::Has, l));
          *spec += inner;
        } else if (has_args && (name == "nth-child" || name == "nth-last-child" || name == "nth-of-type" ||
                                name == "nth-last-of-type")) {
          i32 a, b;
          Str arg = args;
          isize of = find(arg, Str(" of "));
          if (of >= 0) arg = sub(arg, 0, (usize)of);  // "of S" is not supported: match all
          if (!parse_nth(arg, &a, &b)) return ok = false;
          out->add(mk_nth(a, b, name == "nth-last-child" || name == "nth-last-of-type",
                          name == "nth-of-type" || name == "nth-last-of-type"));
          *spec += kSpecB;
        } else if (has_args && name == "dir") {
          Cond d;
          d.kind = CondKind::Dir;
          d.num = trim(args) == "rtl" ? 1 : 0;
          out->add(d);
          *spec += kSpecB;
        } else if (!has_args && name == "root") {
          CondList root;
          // :root is the element without a parent: no ancestor at all.
          Cond nv = mk_relation(root, Combinator::Child);
          out->add(mk_list(CondKind::Not, nv.list));
          *spec += kSpecB;
        } else {
          if (has_args || !pseudo_class_conds(name, out)) out->add(mk_never());
          *spec += kSpecB;
        }
        any = true;
      } else {
        break;
      }
    }
    return any;
  }

  bool complex(Complex* out, bool relative, u32* spec) {
    Compound parts[8];
    Combinator combs[8];
    u32 n = 0;
    ws();
    if (relative) {
      out->relative = true;
      out->lead = Combinator::Descendant;
      char c = peek();
      if (c == '>' || c == '+' || c == '~') {
        out->lead = c == '>' ? Combinator::Child : c == '+' ? Combinator::Next : Combinator::Subsequent;
        i++;
        ws();
      }
    }
    for (;;) {
      CondList l;
      if (!compound(&l, spec)) return ok = false;
      if (n >= 8) return ok = false;
      parts[n++] = persist_compound(l);
      usize before = i;
      ws();
      char c = peek();
      if (at_end() || c == ',' || c == ')') break;
      Combinator comb;
      if (c == '>') comb = Combinator::Child, i++;
      else if (c == '+') comb = Combinator::Next, i++;
      else if (c == '~') comb = Combinator::Subsequent, i++;
      else if (i > before) comb = Combinator::Descendant;
      else return ok = false;
      ws();
      combs[n - 1] = comb;
    }
    out->parts = cls_copy(parts, n);
    out->combs = n > 1 ? cls_copy(combs, n - 1) : nullptr;
    out->count = (u16)n;
    return true;
  }

  const SelList* list(bool relative, u32* spec) {
    Complex items[8];
    u32 n = 0;
    *spec = 0;
    for (;;) {
      u32 sp = 0;
      if (n >= 8 || !complex(&items[n++], relative, &sp)) {
        ok = false;
        return nullptr;
      }
      *spec = spec_max(*spec, sp);
      ws();
      if (peek() == ',') {
        i++;
        continue;
      }
      break;
    }
    ws();
    if (!at_end()) ok = false;
    SelList* l = cls_new_array<SelList>(1);
    l->items = cls_copy(items, n);
    l->count = (u16)n;
    return l;
  }
};

// ---------------------------------------------------------------------------------------------
// Variants

// One alternative of a compiled variant chain (an arbitrary variant with a selector list makes
// several). The current compound is the last hop's, or the owner's when there are none.
struct SelB {
  CondList owner;
  struct Hop {
    Combinator comb = Combinator::Descendant;
    CondList conds;
  } path[4];
  u32 npath = 0;
  Pseudo pseudo = Pseudo::None;
  u8 remap = 0;  // 1: ::placeholder, 2: ::selection, 3: scrollbar-hover:, 4: scrollbar-active:
  u32 spec = kSpecB;  // the class itself
  bool never = false;
  bool ignore = false;  // a pseudo-element we do not style (::file-selector-button, ::first-line...)
  CondList& cur() { return npath ? path[npath - 1].conds : owner; }
  bool add(const Cond& c) {
    if (!cur().add(c)) never = true;
    return true;
  }
  bool hop(Combinator comb) {
    if (npath >= IW_COUNT(path)) return never = true;
    path[npath].comb = comb;
    path[npath].conds = CondList();
    npath++;
    return true;
  }
};

// The alternatives of a variant chain under construction (a selector list in an arbitrary
// variant makes several; past kMaxAlts they never match). Scratch memory, allocated once per
// class string.
constexpr u32 kMaxAlts = 8;
struct SelAlts {
  SelB* v = nullptr;
  SelB* tmp = nullptr;  // where apply_variant rebuilds the list
  u32 len = 0;
  void init() {
    v = arena_array<SelB>(scratch(), kMaxAlts);
    tmp = arena_array<SelB>(scratch(), kMaxAlts);
  }
  void reset() {
    IW_NEW(&v[0]) SelB();
    len = 1;
  }
  SelB* begin() { return v; }
  SelB* end() { return v + len; }
  SelB& operator[](u32 i) { return v[i]; }
};

// A growable array in the scratch arena, for compile_set's temporaries (no heap traffic). Only
// valid inside the ArenaScope it was filled in.
template<typename T> struct ScratchArray {
  T* data = nullptr;
  u32 len = 0, cap = 0;
  void push(const T& x) {
    if (len == cap) {
      u32 nc = cap ? cap * 2 : 16;
      T* d = arena_array<T>(scratch(), nc);
      if (len) memcpy((void*)d, (const void*)data, len * sizeof(T));
      data = d, cap = nc;
    }
    u32 n = len;
    IW_NEW(&data[n]) T(x);
    len = n + 1;
  }
  void append(const T* p, u32 n) {
    for (u32 i = 0; i < n; i++) push(p[i]);
  }
  void clear() { len = 0; }
  T& operator[](u32 i) { return data[i]; }
  T* begin() { return data; }
  T* end() { return data + len; }
};

using class_check::VariantOrder;
using class_check::kVariantOrder;

u16 variant_order(Str root) {
  for (const VariantOrder& v : kVariantOrder)
    if (root == cstr(v.name)) return v.order;
  return 0;
}

bool is_static_variant(Str name) {
  if (name == "not" || name == "group" || name == "peer" || name == "in" || name == "has" || name == "aria" ||
      name == "data" || name == "nth" || name == "nth-last" || name == "nth-of-type" || name == "nth-last-of-type" ||
      name == "supports" || name == "max" || name == "min" || name == "@max" || name == "@" || name == "@min")
    return false;
  return variant_order(name) != 0;
}

// Strings with JavaScript's ordering (UTF-16 code units; byte order for ASCII).
i32 js_compare(Str a, Str b) {
  usize n = min(a.len(), b.len());
  i32 c = n ? memcmp(a.ptr, b.ptr, n) : 0;
  if (c) return c < 0 ? -1 : 1;
  return a.len() < b.len() ? -1 : a.len() > b.len() ? 1 : 0;
}

}  // namespace classes_impl

i32 compare_variants(const VariantKey& a, const VariantKey& z) {
  using namespace classes_impl;
  if (&a == &z) return 0;
  if (a.kind == 3 && z.kind == 3) return js_compare(a.value, z.value);
  if (a.kind == 3) return 1;
  if (z.kind == 3) return -1;
  if (a.order != z.order) return a.order < z.order ? -1 : 1;
  if (a.kind == 2 && z.kind == 2) {
    i32 c = (a.inner && z.inner) ? compare_variants(*a.inner, *z.inner) : 0;
    if (c) return c;
    if (!a.modifier.empty() && !z.modifier.empty()) return js_compare(a.modifier, z.modifier);
    if (!a.modifier.empty()) return 1;
    if (!z.modifier.empty()) return -1;
    return 0;
  }
  if (a.by_value && z.by_value) {
    if (a.breakpoint == z.breakpoint) return 0;
    return (a.breakpoint < z.breakpoint ? -1 : 1) * a.value_dir;
  }
  if (a.kind == 0 && z.kind == 0) return 0;
  if (a.value.empty() && z.value.empty()) return 0;
  if (a.value.empty()) return -1;
  if (z.value.empty()) return 1;
  if (a.arbitrary_value != z.arbitrary_value) return a.arbitrary_value ? 1 : -1;
  return js_compare(a.value, z.value);
}

namespace classes_impl {

VariantKey* new_key() { return cls_new_array<VariantKey>(1); }

// Splits "name-value" variants into a functional root and its value (longest root first).
bool split_functional(Str v, Str* root, Str* value) {
  for (const char* r : class_check::kFunctionalVariants) {
    Str rs = cstr(r);
    if (v.len() > rs.len() + 1 && starts_with(v, rs) && v[rs.len()] == '-') {
      *root = rs;
      *value = sub(v, rs.len() + 1);
      return true;
    }
  }
  return false;
}

// Conditions for an attribute variant value: "state=open" -> [data-state="open"], "slot" -> [data-slot],
// "motion^=from-" -> [data-motion^="from-"] (the selector operators ~= |= ^= $= *=).
bool attr_variant(Str prefix, Str value, bool arbitrary, bool aria, CondList* out) {
  String name;
  name.append(prefix);
  if (arbitrary) {
    isize eq = find(value, '=');
    Str key = eq < 0 ? value : sub(value, 0, (usize)eq);
    AttrOp op = AttrOp::Equals;
    if (key.len()) {
      switch (key[key.len() - 1]) {
        case '~': op = AttrOp::Includes; break;
        case '|': op = AttrOp::DashMatch; break;
        case '^': op = AttrOp::Prefix; break;
        case '$': op = AttrOp::Suffix; break;
        case '*': op = AttrOp::Substring; break;
        default: break;
      }
      if (op != AttrOp::Equals) key = sub(key, 0, key.len() - 1);
    }
    name.append(trim(key));
    if (eq < 0) return out->add(mk_attr(name.str(), AttrOp::Exists, {}));
    Str v = trim(sub(value, (usize)eq + 1));
    bool insensitive = false;
    if (v.len() > 2 && (ends_with(v, " i") || ends_with(v, " I"))) insensitive = true, v = trim(sub(v, 0, v.len() - 2));
    if (v.len() >= 2 && (v[0] == '"' || v[0] == '\'') && v[v.len() - 1] == v[0]) v = sub(v, 1, v.len() - 2);
    return out->add(mk_attr(name.str(), op, v, insensitive));
  }
  name.append(value);
  if (aria) return out->add(mk_attr(name.str(), AttrOp::Equals, "true"));
  return out->add(mk_attr(name.str(), AttrOp::Exists, {}));
}

// the theme stylesheet custom variants: &:where([data-state="open"]), &:where([data-open]:not([data-open="false"]))...
bool ui_data_variant(Str name, CondList* out) {
  struct {
    const char* n;
    const char* state;  // [data-state=...] alternative, null when none
    const char* attr;   // [data-attr]:not([data-attr="false"]) alternative, null when none
    const char* eq;     // [data-attr="value"] (selected, horizontal, vertical)
  } table[] = {{"data-open", "open", "data-open", nullptr},
               {"data-closed", "closed", "data-closed", nullptr},
               {"data-checked", "checked", "data-checked", nullptr},
               {"data-unchecked", "unchecked", "data-unchecked", nullptr},
               {"data-selected", nullptr, nullptr, "data-selected=true"},
               {"data-disabled", nullptr, "data-disabled", "data-disabled=true"},
               {"data-active", "active", "data-active", nullptr},
               {"data-horizontal", nullptr, nullptr, "data-orientation=horizontal"},
               {"data-vertical", nullptr, nullptr, "data-orientation=vertical"}};
  for (auto& t : table) {
    if (name != cstr(t.n)) continue;
    Complex items[3];
    u32 n = 0;
    auto add_item = [&](const CondList& l) {
      Compound* part = cls_new_array<Compound>(1);
      *part = persist_compound(l);
      items[n].parts = part;
      items[n].count = 1;
      n++;
    };
    if (t.state) {
      CondList l;
      l.add(mk_attr("data-state", AttrOp::Equals, cstr(t.state)));
      add_item(l);
    }
    if (t.attr) {
      CondList l, notl;
      l.add(mk_attr(cstr(t.attr), AttrOp::Exists, {}));
      notl.add(mk_attr(cstr(t.attr), AttrOp::Equals, "false"));
      l.add(mk_list(CondKind::Not, list_of_compound(notl)));
      add_item(l);
    }
    if (t.eq) {
      Str e = cstr(t.eq);
      isize at = find(e, '=');
      CondList l;
      l.add(mk_attr(sub(e, 0, (usize)at), AttrOp::Equals, sub(e, (usize)at + 1)));
      add_item(l);
    }
    SelList* list = cls_new_array<SelList>(1);
    list->items = cls_copy(items, n);
    list->count = (u16)n;
    return out->add(mk_list(CondKind::Is, list));  // :where(): no specificity
  }
  return false;
}

// Media and container query values: theme names or arbitrary lengths ("[800px]", "[40rem]").
bool breakpoint_px(Str v, bool container, f32* px) {
  if (v.len() >= 2 && v[0] == '[' && v[v.len() - 1] == ']') {
    ArenaScope scope(scratch());
    Str inner = trim(decode_arbitrary(sub(v, 1, v.len() - 2)));
    LenVal lv;
    if (!parse_length(inner, &lv) || lv.expr || lv.len.pct || lv.len.vw || lv.len.vh) return false;
    *px = lv.len.px + lv.len.em * kRemPx;
    return true;
  }
  return container ? theme_container(v, px) : theme_breakpoint(v, px);
}

// A variant that adds conditions to one element (usable inside group-*, peer-*, has-*, not-*, in-*).
// key receives the sort key; spec the specificity it adds.
bool compound_variant(Str v, CondList* out, u32* spec, VariantKey* key);

// group-* / peer-*: the inner variant applied to an ancestor (previous sibling) with the marker class.
bool marker_variant(Str root, Str inner, Str modifier, CondList* out, u32* spec, VariantKey* key) {
  CondList ctx;
  String cls;
  cls.append(root);
  if (!modifier.empty()) {
    cls.append("/");
    cls.append(modifier);
  }
  ctx.add(mk_class(cls.str()));
  VariantKey* ik = new_key();
  u32 ispec = 0;
  if (!compound_variant(inner, &ctx, &ispec, ik)) return false;
  key->kind = 2;
  key->order = variant_order(root);
  key->inner = ik;
  key->modifier = cls_str(modifier);
  *spec += ispec;
  return out->add(mk_relation(ctx, root == "group" ? Combinator::Descendant : Combinator::Subsequent));
}

bool compound_variant(Str v, CondList* out, u32* spec, VariantKey* key) {
  // Modifier (group-hover/name).
  Str parts[3];
  u32 nparts = segment(v, '/', parts, 3);
  if (nparts > 2) return false;
  Str base = parts[0], modifier = nparts == 2 ? parts[1] : Str();
  // Arbitrary: [&:hover], [.x_&], [[data-a=b]_&]...
  if (base.len() >= 2 && base[0] == '[' && base[base.len() - 1] == ']' && modifier.empty()) {
    ArenaScope scope(scratch());
    Str sel = decode_arbitrary(sub(base, 1, base.len() - 2));
    key->kind = 3;
    key->order = 0xFFFF;
    key->value = cls_str(sel);
    bool relative = sel.len() && (sel[0] == '>' || sel[0] == '+' || sel[0] == '~');
    if (relative) return false;  // only inside has-[...]
    SelParser p{sel};
    u32 sspec = 0;
    bool has_self = find(sel, '&') >= 0;
    const SelList* list = p.list(false, &sspec);
    if (!p.ok || p.pseudo != Pseudo::None || p.pseudo_remap || !list) return false;
    if (!has_self) {
      *spec += sspec;  // &:is(sel)
      if (list->count == 1 && list->items[0].count == 1) {
        const Compound& c = list->items[0].parts[0];
        for (u32 k = 0; k < c.count; k++) out->add(c.conds[k]);
        return true;
      }
      return out->add(mk_list(CondKind::Is, list));
    }
    // With &: only selectors where & is the subject (the last compound) stay on one element.
    if (list->count != 1) return false;
    const Complex& cx = list->items[0];
    const Compound& last = cx.parts[cx.count - 1];
    bool self_last = false;
    for (u32 k = 0; k < last.count; k++) self_last |= last.conds[k].kind == CondKind::Self;
    if (!self_last) return false;
    *spec += sspec;
    for (u32 k = 0; k < last.count; k++)
      if (last.conds[k].kind != CondKind::Self) out->add(last.conds[k]);
    if (cx.count > 1) out->add(mk_list(CondKind::Is, list));
    return true;
  }
  // Static pseudo-class variants.
  u16 order = variant_order(base);
  if (order && is_static_variant(base) && modifier.empty()) {
    key->kind = 0;
    key->order = order;
    struct {
      const char* n;
      const char* pc;
    } map[] = {{"first", "first-child"}, {"last", "last-child"}, {"only", "only-child"}, {"odd", ""}, {"even", ""},
               {"first-of-type", "first-of-type"}, {"last-of-type", "last-of-type"}, {"only-of-type", "only-of-type"},
               {"open", "open"}, {"checked", "checked"}, {"indeterminate", "indeterminate"},
               {"placeholder-shown", "placeholder-shown"}, {"optional", "optional"}, {"required", "required"},
               {"valid", "valid"}, {"invalid", "invalid"}, {"user-valid", "user-valid"},
               {"user-invalid", "user-invalid"}, {"read-only", "read-only"}, {"empty", "empty"},
               {"focus-within", "focus-within"}, {"hover", "hover"}, {"focus", "focus"},
               {"focus-visible", "focus-visible"}, {"active", "active"}, {"enabled", "enabled"},
               {"disabled", "disabled"}};
    for (auto& m : map) {
      if (base != cstr(m.n)) continue;
      *spec += kSpecB;
      if (base == "odd") return out->add(mk_nth(2, 1, false, false));
      if (base == "even") return out->add(mk_nth(2, 0, false, false));
      return pseudo_class_conds(cstr(m.pc), out);
    }
    if (base == "inert") {
      // &:is([inert], [inert] *)
      CondList a;
      a.add(mk_attr("inert", AttrOp::Exists, {}));
      Cond anc = mk_relation(a, Combinator::Descendant);
      Complex items[2];
      Compound* p0 = cls_new_array<Compound>(1);
      *p0 = persist_compound(a);
      items[0].parts = p0;
      items[0].count = 1;
      items[1] = anc.list->items[0];
      SelList* l = cls_new_array<SelList>(1);
      l->items = cls_copy(items, 2);
      l->count = 2;
      *spec += kSpecB;
      return out->add(mk_list(CondKind::Is, l));
    }
    if (base == "dark") {
      Cond d;
      d.kind = CondKind::Dark;
      *spec += kSpecB;
      return out->add(d);
    }
    if (base == "ltr" || base == "rtl") {
      Cond d;
      d.kind = CondKind::Dir;
      d.num = base == "rtl" ? 1 : 0;
      return out->add(d);
    }
    if (ui_data_variant(base, out)) return true;
    if (base == "visited" || base == "target" || base == "default" || base == "autofill" || base == "in-range" ||
        base == "out-of-range") {
      *spec += kSpecB;
      return out->add(mk_never());
    }
    return false;  // media, pseudo-elements and *, **: not a compound
  }
  Str root, value;
  if (!split_functional(base, &root, &value)) return false;
  key->order = variant_order(root);
  bool arbitrary = value.len() >= 2 && value[0] == '[' && value[value.len() - 1] == ']';
  bool var_value = value.len() >= 2 && value[0] == '(' && value[value.len() - 1] == ')';
  if (root == "group" || root == "peer") return marker_variant(root, value, modifier, out, spec, key);
  if (!modifier.empty()) return false;
  if (root == "not" || root == "in" || root == "has") {
    VariantKey* ik = new_key();
    key->kind = 2;
    key->inner = ik;
    CondList inner;
    u32 ispec = 0;
    if (root == "has" && arbitrary) {
      // has-[>svg], has-[[data-variant=inset]], has-[:disabled]: a relative selector.
      ArenaScope scope(scratch());
      Str sel = decode_arbitrary(sub(value, 1, value.len() - 2));
      ik->kind = 3;
      ik->order = 0xFFFF;
      ik->value = cls_str(sel);
      SelParser p{sel};
      const SelList* list = p.list(true, &ispec);
      if (!p.ok || p.saw_self || !list) return false;
      *spec += ispec;
      return out->add(mk_list(CondKind::Has, list));
    }
    if (!compound_variant(value, &inner, &ispec, ik)) {
      if (root == "not") {
        // not-<media>: the negated media query.
        Str mroot, mval;
        f32 px;
        if (theme_breakpoint(value, &px)) {
          ik->kind = 0, ik->order = variant_order(value), ik->by_value = true, ik->breakpoint = px;
          return out->add(mk_media(MediaFeature::MaxWidth, px));
        }
        if (split_functional(value, &mroot, &mval) && (mroot == "max" || mroot == "min") && breakpoint_px(mval, false, &px)) {
          ik->kind = 1, ik->order = variant_order(mroot), ik->by_value = true, ik->breakpoint = px;
          ik->value_dir = mroot == "max" ? -1 : 1;
          return out->add(mk_media(mroot == "max" ? MediaFeature::MinWidth : MediaFeature::MaxWidth, px));
        }
      }
      return false;
    }
    if (root == "in") {
      *spec += 0;
      return out->add(mk_relation(inner, Combinator::Descendant));
    }
    *spec += ispec;
    return out->add(mk_list(root == "not" ? CondKind::Not : CondKind::Has, list_of_compound(inner)));
  }
  if (root == "aria" || root == "data") {
    key->kind = 1;
    key->arbitrary_value = arbitrary;
    Str val = value;
    ArenaScope scope(scratch());
    if (arbitrary) val = decode_arbitrary(sub(value, 1, value.len() - 2));
    else if (var_value) return false;
    key->value = cls_str(val);
    *spec += kSpecB;
    return attr_variant(root == "aria" ? Str("aria-") : Str("data-"), val, arbitrary, root == "aria", out);
  }
  if (root == "nth" || root == "nth-last" || root == "nth-of-type" || root == "nth-last-of-type") {
    key->kind = 1;
    key->arbitrary_value = arbitrary;
    i32 a = 0, b = 0;
    Str val = value;
    ArenaScope scope(scratch());
    if (arbitrary) val = decode_arbitrary(sub(value, 1, value.len() - 2));
    else if (!is_positive_integer(value)) return false;
    key->value = cls_str(val);
    if (!parse_nth(val, &a, &b)) return false;
    *spec += kSpecB;
    return out->add(mk_nth(a, b, root == "nth-last" || root == "nth-last-of-type",
                           root == "nth-of-type" || root == "nth-last-of-type"));
  }
  return false;
}

// Applies one variant of a chain to every alternative. Returns false for unknown variants.
bool apply_variant(Str v, SelAlts& alts, VariantKey* key) {
  // Target changes and pseudo-elements first.
  if (v == "*" || v == "**") {
    key->kind = 0;
    key->order = variant_order(v);
    for (SelB& s : alts) s.hop(v == "*" ? Combinator::Child : Combinator::Descendant);
    return true;
  }
  if (v == "marker") {
    // `& *::marker, &::marker`: the markers of the list items inside and the element's own.
    key->kind = 0;
    key->order = variant_order(v);
    u32 nout = 0;
    for (const SelB& base : alts) {
      if (nout + 2 > kMaxAlts) {
        for (u32 i = 0; i < nout; i++) alts.tmp[i].never = true;
        break;
      }
      SelB& inner = *IW_NEW(&alts.tmp[nout++]) SelB(base);
      inner.hop(Combinator::Descendant);
      inner.pseudo = Pseudo::Marker;
      inner.spec += kSpecC;
      SelB& own = *IW_NEW(&alts.tmp[nout++]) SelB(base);
      own.pseudo = Pseudo::Marker;
      own.spec += kSpecC;
    }
    swap(alts.v, alts.tmp);
    alts.len = nout;
    return true;
  }
  struct {
    const char* n;
    u8 remap;
    Pseudo pseudo;
    bool never;
  } pseudos[] = {{"placeholder", 1, Pseudo::None, false}, {"selection", 2, Pseudo::None, false},
                 {"before", 0, Pseudo::Before, false}, {"after", 0, Pseudo::After, false},
                 {"file", 0, Pseudo::None, true}, {"first-letter", 0, Pseudo::None, true},
                 {"first-line", 0, Pseudo::None, true}, {"backdrop", 0, Pseudo::None, true},
                 {"details-content", 0, Pseudo::None, true}};
  for (auto& p : pseudos) {
    if (v != cstr(p.n)) continue;
    key->kind = 0;
    key->order = variant_order(v);
    for (SelB& s : alts) {
      if (p.never) s.ignore = true;
      if (p.remap) s.remap = p.remap;
      if (p.pseudo != Pseudo::None) s.pseudo = p.pseudo;
      s.spec += kSpecC;
    }
    return true;
  }
  // This library's scrollbar states: a scrollbar under the pointer, a dragged thumb. Scrollbar
  // utilities under them set the properties of that state (paint picks them per scrollbar).
  if (v == "scrollbar-hover" || v == "scrollbar-active") {
    key->kind = 0;
    key->order = variant_order(v);
    for (SelB& s : alts) {
      s.remap = v == "scrollbar-hover" ? 3 : 4;
      s.spec += kSpecB;
    }
    return true;
  }
  // Media queries.
  f32 px;
  if (theme_breakpoint(v, &px)) {
    key->kind = 0, key->order = variant_order(v), key->by_value = true, key->breakpoint = px;
    for (SelB& s : alts) s.owner.add(mk_media(MediaFeature::MinWidth, px));
    return true;
  }
  struct {
    const char* n;
    MediaFeature f;
    f32 value;
  } media[] = {{"motion-safe", MediaFeature::ReducedMotion, 0}, {"motion-reduce", MediaFeature::ReducedMotion, 1},
               {"portrait", MediaFeature::Portrait, 1}, {"landscape", MediaFeature::Portrait, 0},
               {"pointer-coarse", MediaFeature::CoarsePointer, 1}, {"pointer-fine", MediaFeature::CoarsePointer, 0},
               {"any-pointer-coarse", MediaFeature::CoarsePointer, 1},
               {"any-pointer-fine", MediaFeature::CoarsePointer, 0}, {"print", MediaFeature::Never, 0},
               {"contrast-more", MediaFeature::Never, 0}, {"contrast-less", MediaFeature::Never, 0},
               {"forced-colors", MediaFeature::Never, 0}, {"inverted-colors", MediaFeature::Never, 0},
               {"pointer-none", MediaFeature::Never, 0}, {"any-pointer-none", MediaFeature::Never, 0},
               {"noscript", MediaFeature::Never, 0}};
  if (v == "starting") {
    // @starting-style (the initial values of enter transitions) is not modeled: ignored.
    key->kind = 0;
    key->order = variant_order(v);
    for (SelB& s : alts) s.ignore = true;
    return true;
  }
  for (auto& m : media) {
    if (v != cstr(m.n)) continue;
    key->kind = 0;
    key->order = variant_order(v);
    for (SelB& s : alts) s.owner.add(mk_media(m.f, m.value));
    return true;
  }
  Str root, value;
  if (split_functional(v, &root, &value) && (root == "max" || root == "min")) {
    if (!breakpoint_px(value, false, &px)) return false;
    key->kind = 1, key->order = variant_order(root), key->by_value = true, key->breakpoint = px;
    key->value_dir = root == "max" ? -1 : 1;
    key->value = cls_str(value);
    for (SelB& s : alts) s.owner.add(mk_media(root == "max" ? MediaFeature::MaxWidth : MediaFeature::MinWidth, px));
    return true;
  }
  if (root == "supports") {
    key->kind = 1, key->order = variant_order(root), key->value = cls_str(value);
    bool negated = find(value, Str("not")) >= 0;
    if (negated)
      for (SelB& s : alts) s.owner.add(mk_media(MediaFeature::Never, 0));
    return true;
  }
  // Container queries: @sm, @md/name, @[300px], @min-md, @max-[400px]/name.
  if (v.len() > 1 && v[0] == '@') {
    Str parts[3];
    u32 n = segment(v, '/', parts, 3);
    if (n > 2) return false;
    Str q = sub(parts[0], 1), name = n == 2 ? parts[1] : Str();
    bool is_max = false;
    if (starts_with(q, "max-")) is_max = true, q = sub(q, 4);
    else if (starts_with(q, "min-")) q = sub(q, 4);
    if (!breakpoint_px(q, true, &px)) return false;
    key->kind = 1;
    key->order = is_max ? variant_order("@max") : variant_order("@");
    key->by_value = true;
    key->breakpoint = px;
    key->value_dir = is_max ? -1 : 1;
    key->modifier = cls_str(name);
    for (SelB& s : alts) {
      Cond c;
      c.kind = CondKind::Container;
      c.op = is_max ? 1 : 0;
      c.num = px;
      c.name = cls_str(name);
      s.owner.add(c);
    }
    return true;
  }
  // Arbitrary variants that move the target or keep the pseudo-element: parse fully.
  if (v.len() >= 2 && v[0] == '[' && v[v.len() - 1] == ']') {
    ArenaScope scope(scratch());
    Str sel = decode_arbitrary(sub(v, 1, v.len() - 2));
    key->kind = 3;
    key->order = 0xFFFF;
    key->value = cls_str(sel);
    if (sel.len() && (sel[0] == '>' || sel[0] == '+' || sel[0] == '~')) return false;
    if (sel.len() && sel[0] == '@') {
      // [@media(...)]: unsupported at-rules never match.
      for (SelB& s : alts) s.never = true;
      return true;
    }
    bool has_self = find(sel, '&') >= 0;
    SelParser p{sel};
    u32 sspec = 0;
    const SelList* list = p.list(false, &sspec);
    if (!p.ok || !list) return false;
    u32 nout = 0;
    bool overflow = false;
    for (const SelB& base : alts) {
      for (u32 li = 0; li < list->count; li++) {
        if (nout == kMaxAlts) {
          overflow = true;
          break;
        }
        SelB& s = *IW_NEW(&alts.tmp[nout++]) SelB(base);
        const Complex& cx = list->items[li];
        u32 item_spec = sspec;
        if (p.pseudo != Pseudo::None) s.pseudo = p.pseudo;
        if (p.pseudo_remap) s.remap = p.pseudo_remap;
        if (!has_self) {
          // &:is(sel)
          s.spec += sspec;
          if (cx.count == 1 && list->count == 1) {
            for (u32 k = 0; k < cx.parts[0].count; k++) s.add(cx.parts[0].conds[k]);
          } else {
            s.add(mk_list(CondKind::Is, list));
          }
          break;  // the whole list went into :is()
        }
        s.spec += item_spec;
        // Find the compound holding &.
        i32 self_at = -1;
        for (u32 k = 0; k < cx.count; k++)
          for (u32 m = 0; m < cx.parts[k].count; m++)
            if (cx.parts[k].conds[m].kind == CondKind::Self) self_at = (i32)k;
        if (self_at < 0) {
          // A list item without & is relative to it (CSS nesting): & <item>.
          s.hop(Combinator::Descendant);
          for (u32 k = 0; k < cx.count; k++) {
            if (k > 0) s.hop(cx.combs[k - 1]);
            for (u32 m = 0; m < cx.parts[k].count; m++) s.add(cx.parts[k].conds[m]);
          }
          continue;
        }
        // Left of &: context of the current element.
        if (self_at > 0) {
          Complex* ctx = cls_new_array<Complex>(1);
          ctx->parts = cx.parts;
          ctx->combs = cx.combs;
          ctx->count = (u16)(self_at + 1);
          SelList* l = cls_new_array<SelList>(1);
          l->items = ctx;
          l->count = 1;
          s.add(mk_list(CondKind::Is, l));
        }
        // & compound: its other conditions apply to the current element.
        const Compound& sc = cx.parts[self_at];
        for (u32 m = 0; m < sc.count; m++)
          if (sc.conds[m].kind != CondKind::Self) s.add(sc.conds[m]);
        // Right of &: hops to a new target.
        for (u32 k = (u32)self_at + 1; k < cx.count; k++) {
          s.hop(cx.combs[k - 1]);
          for (u32 m = 0; m < cx.parts[k].count; m++) s.add(cx.parts[k].conds[m]);
        }
      }
    }
    if (overflow)
      for (u32 i = 0; i < nout; i++) alts.tmp[i].never = true;
    swap(alts.v, alts.tmp);
    alts.len = nout;
    return true;
  }
  // Everything else adds conditions to the current element.
  for (SelB& s : alts) {
    CondList conds;
    u32 spec = 0;
    VariantKey k;
    if (!compound_variant(v, &conds, &spec, &k)) return false;
    *key = k;
    for (u32 i = 0; i < conds.n; i++) s.add(conds.c[i]);
    s.spec += spec;
  }
  return true;
}

// ---------------------------------------------------------------------------------------------
// Assembling a class set

// Sort runs of variants alphabetically, keeping order-sensitive ones
// (arbitrary variants, *, **, pseudo-elements) in place. Returns a hash of the canonical chain.
u64 modifier_id(const Cand& c) {
  static const char* sensitive[] = {"*", "**", "after", "backdrop", "before", "details-content", "file",
                                    "first-letter", "first-line", "marker", "placeholder", "selection"};
  Str sorted[24];
  u32 n = 0, run = 0;
  auto flush = [&]() {
    // insertion sort of sorted[run..n)
    for (u32 i = run + 1; i < n; i++)
      for (u32 j = i; j > run && js_compare(sorted[j - 1], sorted[j]) > 0; j--) swap(sorted[j - 1], sorted[j]);
  };
  for (u32 i = 0; i < c.variant_count; i++) {
    Str v = c.variants[i];
    bool sens = v.len() && v[0] == '[';
    for (const char* s : sensitive) sens |= v == cstr(s);
    if (sens) {
      flush();
      sorted[n++] = v;
      run = n;
    } else {
      sorted[n++] = v;
    }
  }
  flush();
  u64 h = c.important ? 0x9e3779b97f4a7c15ull : 1;
  for (u32 i = 0; i < n; i++) h = hash_combine(h, hash_bytes(sorted[i].ptr, sorted[i].len(), i + 1));
  return h;
}

struct RuleB {
  u32 cand;  // candidate index
  u32 alt;
  u32 seq;   // creation order (stable sorts)
  Rule rule;
  Str chain;
  bool child_target;
};

struct CandB {
  Out* out;
  Cand* cand;
  u64 mod_id;
  bool removed = false;
  const VariantKey* keys[24];
  u32 nkeys = 0;
  u16 order[16];
  u32 norder = 0;
};

// the compiler's CSS order of two rules (compileCandidates' sort): variants as bitmasks, then the
// first differing property, then more declarations first, then the class name.
i32 compare_utilities(const Rule& a, const Rule& z) {
  u32 n = min(a.variant_count, z.variant_count);
  for (u32 i = 0; i < n; i++) {
    i32 c = compare_variants(*a.variants[i], *z.variants[i]);
    if (c) return c;
  }
  if (a.variant_count != z.variant_count) return a.variant_count < z.variant_count ? -1 : 1;
  u32 k = 0;
  while (k < a.prop_order_count && k < z.prop_order_count && a.prop_order[k] == z.prop_order[k]) k++;
  u32 pa = k < a.prop_order_count ? a.prop_order[k] : 0xFFFFFFFFu;
  u32 pz = k < z.prop_order_count ? z.prop_order[k] : 0xFFFFFFFFu;
  if (pa != pz) return pa < pz ? -1 : 1;
  if (a.prop_count != z.prop_count) return a.prop_count > z.prop_count ? -1 : 1;
  return js_compare(a.name, z.name);
}

template<typename T, typename Less> void insertion_sort(T* v, u32 n, Less less) {
  for (u32 i = 1; i < n; i++) {
    T x = v[i];
    u32 j = i;
    while (j > 0 && less(x, v[j - 1])) {
      v[j] = v[j - 1];
      j--;
    }
    v[j] = x;
  }
}

void cond_deps(const Cond& c, bool self, u32* deps, u32* self_state, u32* other_state);

void list_deps(const SelList* l, bool self, u32* deps, u32* self_state, u32* other_state, CondKind kind) {
  if (!l) return;
  for (u32 i = 0; i < l->count; i++) {
    const Complex& cx = l->items[i];
    for (u32 p = 0; p < cx.count; p++) {
      // The subject compound of :is/:not stays on the element; other compounds are relatives.
      bool on_self = self && kind != CondKind::Has && p == cx.count - 1;
      if (!on_self) {
        if (kind == CondKind::Has) *deps |= DepDescendants;
        else if (p < cx.count - 1) {
          Combinator comb = cx.combs[p];
          *deps |= (comb == Combinator::Next || comb == Combinator::Subsequent) ? DepSiblings : DepAncestors;
        }
      }
      for (u32 k = 0; k < cx.parts[p].count; k++) cond_deps(cx.parts[p].conds[k], on_self, deps, self_state, other_state);
    }
  }
}

void cond_deps(const Cond& c, bool self, u32* deps, u32* self_state, u32* other_state) {
  switch (c.kind) {
    case CondKind::State:
    case CondKind::NotState:
      if (self) *deps |= DepSelfState, *self_state |= c.bits;
      else *other_state |= c.bits;
      break;
    case CondKind::Attr:
    case CondKind::Class:
      if (self) *deps |= DepSelfAttrs;
      break;
    case CondKind::Nth:
    case CondKind::Empty:
      *deps |= DepPosition;
      break;
    case CondKind::Dark: *deps |= DepDark; break;
    case CondKind::Dir: *deps |= DepDir; break;
    case CondKind::Media:
      *deps |= (c.op == (u8)MediaFeature::MinWidth || c.op == (u8)MediaFeature::MaxWidth ||
                c.op == (u8)MediaFeature::Portrait)
                   ? DepViewport
                   : DepMedia;
      break;
    case CondKind::Container: *deps |= DepContainer; break;
    case CondKind::Not:
    case CondKind::Is:
    case CondKind::Has:
      list_deps(c.list, self, deps, self_state, other_state, c.kind);
      break;
    default:
      break;
  }
}

bool expr_uses_viewport(const Expr* e) {
  if (!e) return false;
  if (e->op == ExprOp::Const) return e->len.vw != 0 || e->len.vh != 0;
  return expr_uses_viewport(e->a) || expr_uses_viewport(e->b) || expr_uses_viewport(e->c);
}

bool decl_uses_viewport(const Decl& d) {
  if (d.kind == DeclKind::Length) return d.len.vw != 0 || d.len.vh != 0;
  if (d.kind == DeclKind::Expr) return expr_uses_viewport(d.expr);
  return false;
}

// The custom properties a declaration reads (var() anywhere in its value).
struct VarReads {
  u16 ids[256];
  u32 n = 0;
  void add(u16 id) {
    for (u32 i = 0; i < n; i++)
      if (ids[i] == id) return;
    IW_CHECK(n < IW_COUNT(ids));  // a missing read would make the cascade reuse stale results
    ids[n++] = id;
  }
};

void expr_reads(const Expr* e, VarReads& r) {
  if (!e) return;
  if (e->op == ExprOp::Var) r.add(e->var);
  expr_reads(e->a, r), expr_reads(e->b, r), expr_reads(e->c, r);
}

void color_reads(const ColorVal& c, VarReads& r) {
  switch (c.kind) {
    case ColorKind::Var:
      r.add(c.var);
      if (c.fallback) color_reads(*c.fallback, r);
      break;
    case ColorKind::Mix:
      color_reads(c.fallback[0], r), color_reads(c.fallback[1], r);
      break;
    case ColorKind::VarAlpha:
      r.add(c.var);
      color_reads(c.fallback[0], r);
      break;
    default:
      break;
  }
}

}  // namespace classes_impl

void css_text_var_refs(Str text, u16* ids, u32* count, u32 max) {
  *count = 0;
  for (isize at = find(text, Str("var(")); at >= 0; at = find(text, Str("var("), (usize)at + 4)) {
    usize i = (usize)at + 4;
    while (i < text.len() && text[i] == ' ') i++;
    usize start = i;
    while (i < text.len() && (text[i] == '-' || text[i] == '_' || (text[i] >= 'a' && text[i] <= 'z') ||
                            (text[i] >= 'A' && text[i] <= 'Z') || (text[i] >= '0' && text[i] <= '9') || (u8)text[i] >= 0x80))
      i++;
    Str name = sub(text, start, i - start);
    if (name.len() < 3 || name[0] != '-' || name[1] != '-') continue;
    u16 id = var_id(name);
    bool dup = false;
    for (u32 k = 0; k < *count; k++) dup |= ids[k] == id;
    if (!dup && *count < max) ids[(*count)++] = id;
  }
}

namespace classes_impl {

void decl_reads(const Decl& d, VarReads& r) {
  switch (d.kind) {
    case DeclKind::Color: color_reads(d.color, r); break;
    case DeclKind::Expr: expr_reads(d.expr, r); break;
    case DeclKind::Shadows:
      for (u32 i = 0; i < d.shadows.count; i++) color_reads(d.shadows.layers[i].color, r);
      break;
    case DeclKind::CssVar: r.add(d.var); [[fallthrough]];
    case DeclKind::Composed:  // background-image: the fallback text of var(--iw-gradient-stops, ...)
    case DeclKind::Text: {
      // Custom property values (and var() fallbacks) are read where they are used.
      u16 ids[64];
      u32 n;
      css_text_var_refs(d.text, ids, &n, IW_COUNT(ids));
      for (u32 i = 0; i < n; i++) r.add(ids[i]);
      break;
    }
    default:
      break;
  }
}

// Numbers the :has() conditions of a compound and the lists inside it (Cond::a), in the set's memory.
void number_has(const Compound& c, u32* next) {
  for (u32 i = 0; i < c.count; i++) {
    Cond& cond = (Cond&)c.conds[i];
    if (cond.kind == CondKind::Has && cond.a == 0) cond.a = *next < 32 ? (i32)++*next : -1;
    if (cond.list)
      for (u32 k = 0; k < cond.list->count; k++) {
        const Complex& cx = cond.list->items[k];
        for (u32 p = 0; p < cx.count; p++) number_has(cx.parts[p], next);
      }
  }
}

// Remaps declarations of ::placeholder and ::selection rules to the pseudo-element properties, and
// those of scrollbar-hover: (3) and scrollbar-active: (4) rules to the scrollbar state properties.
bool remap_decl(Decl& d, u8 remap) {
  if (remap == 1) {
    if (d.prop != Prop::Color) return false;
    d.prop = Prop::PlaceholderColor;
    return true;
  }
  if (remap == 2) {
    if (d.prop == Prop::Color) d.prop = Prop::SelectionColor;
    else if (d.prop == Prop::BackgroundColor) d.prop = Prop::SelectionBackground;
    else return false;
  }
  if (remap == 3 || remap == 4) {
    bool a = remap == 4;
    switch (d.prop) {
      case Prop::ScrollbarWidth:
        d.prop = a ? Prop::ScrollbarWidthActive : Prop::ScrollbarWidthHover;
        return d.kw != KwScrollbarNone;  // a scrollbar cannot hide while the pointer is on it
      case Prop::ScrollbarSizeX: d.prop = a ? Prop::ScrollbarSizeXActive : Prop::ScrollbarSizeXHover; return true;
      case Prop::ScrollbarSizeY: d.prop = a ? Prop::ScrollbarSizeYActive : Prop::ScrollbarSizeYHover; return true;
      case Prop::ScrollbarThumb: d.prop = a ? Prop::ScrollbarThumbActive : Prop::ScrollbarThumbHover; return true;
      case Prop::ScrollbarTrack: d.prop = a ? Prop::ScrollbarTrackActive : Prop::ScrollbarTrackHover; return true;
      default: return false;
    }
  }
  return true;
}

ClassStats g_stats;
bool g_log_unknown = IW_DEBUG != 0;

// Every container contributes the same defaults in the same order. Only the
// target has conditions, so nested containers share one match mask.
u16 append_typeset_rules(ScratchArray<Rule>& rules) {
  static constexpr struct {
    Str target;
    Str utilities[4];
  } styles[] = {
      {"h1", {"text-[1.875em]/tight"}}, {"h2", {"text-[1.5em]/tight"}},
      {"h3", {"text-[1.25em]/tight"}}, {"h4", {"text-[1.125em]/tight"}},
      {":is(h1,h2,h3,h4)", {"font-semibold"}},
      {":is(h1,h2,h3,h4,p,blockquote,ul,ol):not(:first-child)", {"mt-[0.8em]"}},
      {":is(table,pre,[data-slot=code-block]):not(:first-child)", {"mt-[0.8em]"}},
      {"blockquote", {"border-s-2", "ps-[0.875em]", "italic"}},
      {"ul", {"ps-[1.25em]", "list-disc"}}, {"ol", {"ps-[1.25em]", "list-decimal"}},
      {"a[href]", {"underline"}},
      {"code:not(pre code)", {"inline-block", "bg-muted", "px-1", "rounded-sm"}},
      {":is(th,td)", {"border-b", "px-2", "py-1"}},
      {"th", {"font-semibold"}},
  };
  static_assert(IW_COUNT(styles) <= 32, "Typeset defaults must fit the cascade match mask");
  static constexpr Combinator descendant = Combinator::Descendant;
  for (const auto& style : styles) {
    SelParser selector{style.target};
    CondList conditions;
    u32 spec = 0;
    IW_CHECK(selector.compound(&conditions, &spec) && selector.ok && selector.at_end());
    Compound target = persist_compound(conditions);
    ScratchArray<Decl> decls;
    for (Str utility : style.utilities) {
      if (utility.empty()) break;
      Cand c;
      c.base = c.raw = utility;
      Out o;
      IW_CHECK(compile_utility(c, o));
      decls.append(o.decls, o.n);
    }
    Rule r;
    r.name = "typeset";
    r.path_combs = &descendant;
    r.path = cls_copy(&target, 1);
    r.path_len = 1;
    r.decls = cls_copy(decls.data, decls.len);
    r.decl_count = (u16)decls.len;
    rules.push(r);
  }
  return IW_COUNT(styles);
}

ClassSet* compile_set(Str src) {
  ArenaScope scope(scratch());
  ClassSet* set = cls_new_array<ClassSet>(1);
  set->source = cls_str(src);
  src = set->source;
  // Tokens.
  ScratchArray<Str> tokens;
  for (usize i = 0; i < src.len();) {
    while (i < src.len() && is_space(src[i])) i++;
    usize start = i;
    while (i < src.len() && !is_space(src[i])) i++;
    if (i > start) tokens.push(sub(src, start, i - start));
  }
  set->tokens = cls_copy(tokens.data, tokens.len);
  set->token_count = (u16)min<u32>(tokens.len, 0xFFFF);
  for (Str t : tokens) {
    set->dark |= t == "dark";
    set->token_bloom |= 1ull << (class_token_hash(t) & 63);
  }

  ScratchArray<CandB> cands;
  ScratchArray<RuleB> rules;
  SelAlts alts;
  alts.init();
  u32 seq = 0;
  bool typeset = false;
  for (Str tok : tokens) {
    Cand* c = arena_new<Cand>(scratch());
    c->raw = tok;
    Str parts[25];
    u32 n = segment(tok, ':', parts, 25);
    if (n > 25 || n == 0) {
      set->unknown++;
      continue;
    }
    c->variant_count = n - 1;
    for (u32 i = 0; i + 1 < n; i++) c->variants[i] = parts[i];
    Str base = parts[n - 1];
    if (base.len() && base[base.len() - 1] == '!') c->important = true, base = sub(base, 0, base.len() - 1);
    else if (base.len() && base[0] == '!') c->important = true, base = sub(base, 1);
    c->base = base;
    Out* o = arena_new<Out>(scratch());
    bool known = compile_utility(*c, *o);
    // Marker classes (group, peer, group/name, peer/name, dark) style nothing by themselves.
    bool marker = base == "group" || base == "peer" || starts_with(base, "group/") || starts_with(base, "peer/") ||
                  base == "dark";
    if (!known) {
      if (tok == "typeset") {
        if (!typeset) set->utilities++;
        typeset = true;
      } else if (!marker) set->unknown++;
      continue;
    }
    // Variants: applied left to right (the leftmost is the outermost in the compiler's nesting).
    alts.reset();
    CandB cb;
    cb.out = o;
    cb.cand = c;
    bool ok = true;
    for (u32 i = 0; i < c->variant_count && ok; i++) {
      VariantKey* key = new_key();
      ok = apply_variant(c->variants[i], alts, key);
      if (ok) {
        // The variant set: distinct variants (equal keys share a bit in the compiler's bitmask).
        bool dup = false;
        for (u32 k = 0; k < cb.nkeys; k++) dup |= compare_variants(*cb.keys[k], *key) == 0;
        if (!dup && cb.nkeys < IW_COUNT(cb.keys)) cb.keys[cb.nkeys++] = key;
      }
    }
    if (!ok) {
      set->unknown++;
      continue;
    }
    if (o->ignored) {
      set->ignored++;
      continue;
    }
    bool never = false, ignore = true;
    for (const SelB& s : alts) never |= s.never, ignore &= s.ignore;
    if (ignore) {
      set->ignored++;
      continue;
    }
    if (never) set->unsupported++;
    insertion_sort(cb.keys, cb.nkeys, [](const VariantKey* a, const VariantKey* b) { return compare_variants(*a, *b) > 0; });
    cb.norder = o->norder;
    memcpy(cb.order, o->order, o->norder * sizeof(u16));
    insertion_sort(cb.order, cb.norder, [](u16 a, u16 b) { return a < b; });
    u32 dedup = 0;
    for (u32 i = 0; i < cb.norder; i++)
      if (!dedup || cb.order[dedup - 1] != cb.order[i]) cb.order[dedup++] = cb.order[i];
    cb.norder = dedup;
    cb.mod_id = modifier_id(*c);
    u32 ci = cands.len;
    cands.push(cb);
    set->utilities++;
    Str chain = n > 1 ? sub(tok, 0, (usize)(parts[n - 2].ptr + parts[n - 2].len() - tok.ptr)) : Str();
    for (u32 a = 0; a < alts.len; a++) {
      SelB& s = alts[a];
      if (s.never || s.ignore) continue;
      RuleB rb;
      rb.cand = ci;
      rb.alt = a;
      rb.seq = seq++;
      rb.chain = chain;
      rb.child_target = o->child_target;
      Rule& r = rb.rule;
      if (o->child_target) {
        // space-* and divide-*: :where(& > :not(:last-child)), no specificity.
        s.hop(Combinator::Child);
        CondList last;
        last.add(mk_nth(0, 1, true, false));
        s.add(mk_list(CondKind::Not, list_of_compound(last)));
        s.spec = 0;
      }
      r.owner = persist_compound(s.owner);
      if (s.npath) {
        Combinator combs[4];
        Compound hops[4];
        for (u32 h = 0; h < s.npath; h++) combs[h] = s.path[h].comb, hops[h] = persist_compound(s.path[h].conds);
        r.path_combs = cls_copy(combs, s.npath);
        r.path = cls_copy(hops, s.npath);
        r.path_len = (u8)s.npath;
      }
      r.pseudo = s.pseudo;
      r.important = c->important;
      r.specificity = s.spec;
      r.variants = cls_copy(cb.keys, cb.nkeys);
      r.variant_count = (u8)cb.nkeys;
      r.prop_count = (u8)min<u32>(o->count, 255);
      r.prop_order = cls_copy(cb.order, cb.norder);
      r.prop_order_count = (u8)cb.norder;
      r.name = tok;
      // Declarations (remapped for ::placeholder / ::selection).
      Decl decls[24];
      u32 nd = 0;
      for (u32 k = 0; k < o->n; k++) {
        Decl d = o->decls[k];
        if (s.remap && !remap_decl(d, s.remap)) continue;
        decls[nd++] = d;
      }
      r.decls = cls_copy(decls, nd);
      r.decl_count = (u16)nd;
      rules.push(rb);
    }
  }

  // class merge: walking backwards, a class removes earlier ones of its group and of the
  // groups it conflicts with, within the same (sorted) variant chain and importance.
  struct Seen {
    u64 mod;
    u16 group;
  };
  ScratchArray<Seen> seen;
  auto is_seen = [&](u64 mod, u16 g) {
    for (const Seen& s : seen)
      if (s.mod == mod && s.group == g) return true;
    return false;
  };
  for (u32 i = cands.len; i-- > 0;) {
    CandB& cb = cands[i];
    u16 g = cb.out->group;
    if (g == TgNone) continue;
    if (is_seen(cb.mod_id, g)) {
      cb.removed = true;
      set->merged++;
      continue;
    }
    seen.push({cb.mod_id, g});
    for (const Conflict& cf : kConflicts)
      if (cf.group == g)
        for (Tg r : cf.removes)
          if (r != TgNone) seen.push({cb.mod_id, (u16)r});
  }

  // the compiler's CSS order, then merge neighbours with the same selector.
  ScratchArray<RuleB> kept;
  for (const RuleB& rb : rules)
    if (!cands[rb.cand].removed) kept.push(rb);
  insertion_sort(kept.data, kept.len, [](const RuleB& a, const RuleB& b) {
    i32 c = compare_utilities(a.rule, b.rule);
    return c < 0 || (c == 0 && a.seq < b.seq);
  });
  ScratchArray<Rule> merged;
  ScratchArray<Decl> decls;
  for (u32 i = 0; i < kept.len;) {
    u32 j = i + 1;
    while (j < kept.len && kept[j].chain == kept[i].chain && kept[j].alt == kept[i].alt &&
           kept[j].rule.important == kept[i].rule.important && kept[j].child_target == kept[i].child_target)
      j++;
    Rule r = kept[i].rule;
    decls.clear();
    for (u32 k = i; k < j; k++) decls.append(kept[k].rule.decls, kept[k].rule.decl_count);
    r.decls = cls_copy(decls.data, decls.len);
    r.decl_count = (u16)decls.len;
    merged.push(r);
    i = j;
  }
  // Cascade order: normal before important, then specificity (stable: the compiler's order breaks ties).
  insertion_sort(merged.data, merged.len, [](const Rule& a, const Rule& b) {
    if (a.important != b.important) return !a.important;
    return a.specificity < b.specificity;
  });
  const u32 defaults = typeset ? append_typeset_rules(merged) : 0;
  ScratchArray<Rule> own, contrib;
  VarReads own_reads, contrib_reads;
  for (Rule& r : merged) {
    u32 deps = 0, self_state = 0, other_state = 0;
    for (u32 k = 0; k < r.owner.count; k++)
      cond_deps(r.owner.conds[k], r.path_len == 0, &deps, &self_state, &other_state);
    for (u32 h = 0; h < r.path_len; h++)
      for (u32 k = 0; k < r.path[h].count; k++) cond_deps(r.path[h].conds[k], false, &deps, &self_state, &other_state);
    if (r.path_len) {
      deps |= DepContributes;
      // Conditions on the owner of a contributed rule are what its descendants depend on.
      for (u32 k = 0; k < r.owner.count; k++) cond_deps(r.owner.conds[k], false, &deps, &self_state, &other_state);
    }
    for (u32 k = 0; k < r.decl_count; k++) {
      const Decl& d = r.decls[k];
      if (decl_uses_viewport(d)) deps |= DepViewportUnits, r.viewport_units = true;
      if (d.inherits() && !prop_inherited(d.prop)) deps |= DepParentStyle;
      decl_reads(d, r.path_len ? contrib_reads : own_reads);
    }
    set->deps |= deps;
    set->self_state |= self_state;
    set->other_state |= other_state;
    (r.path_len ? contrib : own).push(r);
    for (u32 k = 0; k < r.decl_count; k++)
      if (r.decls[k].prop == Prop::ContainerType && r.decls[k].kw != KwNone && r.owner.count == 0 && !r.path_len) {
        set->container = true;
        set->container_name = r.decls[k].text;
      }
  }
  set->rules = cls_copy(own.data, own.len);
  set->rule_count = (u16)own.len;
  // The cascade caches the results of an element's own :has() conditions by their index.
  u32 has_index = 0;
  for (const Rule& r : own) number_has(r.owner, &has_index);
  set->contrib = cls_copy(contrib.data, contrib.len);
  set->contrib_count = (u16)contrib.len;
  set->author_contrib_count = (u16)min<u32>(set->contrib_count, contrib.len - defaults);
  auto store_reads = [](VarReads& r, const u16** ids, u16* count, u64* bloom) {
    // What the defaults of the read properties read (theme variables mapping to tokens, as
    // --color-sidebar: var(--sidebar)) is read too: an override of it changes the result.
    for (u32 i = 0; i < r.n; i++) {
      Str defaults[2];
      u32 nd = var_default_texts(r.ids[i], defaults);
      for (u32 k = 0; k < nd; k++) {
        u16 refs[64];
        u32 nr;
        css_text_var_refs(defaults[k], refs, &nr, IW_COUNT(refs));
        for (u32 j = 0; j < nr; j++) r.add(refs[j]);
      }
    }
    insertion_sort(r.ids, r.n, [](u16 a, u16 b) { return a < b; });
    *ids = cls_copy(r.ids, r.n);
    *count = (u16)r.n;
    for (u32 i = 0; i < r.n; i++) *bloom |= var_bloom_bit(r.ids[i]);
  };
  store_reads(own_reads, &set->var_reads, &set->var_read_count, &set->var_bloom);
  store_reads(contrib_reads, &set->contrib_var_reads, &set->contrib_var_read_count, &set->contrib_var_bloom);

  g_stats.strings++;
  g_stats.rules += own.len + contrib.len;
  for (const Rule& r : merged) g_stats.decls += r.decl_count;
  g_stats.unknown += set->unknown;
  g_stats.ignored += set->ignored;
  g_stats.unsupported += set->unsupported;
  return set;
}

// ---------------------------------------------------------------------------------------------
// Packing. A class string compiles into the staging memory (kept between compiles), which also
// holds what the compile dropped: rules of merged classes, declarations before merging, duplicate
// variant keys. The set's reachable graph is then copied into one exact-size block. Memory the
// sets share (the process arena, static tables) stays where it is; objects referenced twice (a
// declaration's value in the rules of several selectors) are copied once.

ClassMemory g_stage;
constexpr usize kStageKeep = 64 * 1024;

bool in_stage(const void* p) {
  for (ChunkHead* c = (ChunkHead*)g_stage.chunks; c; c = c->next)
    if ((const u8*)p >= (const u8*)c && (const u8*)p < (const u8*)c + c->size) return true;
  return false;
}

// Empties the staging memory, keeping one chunk: as large as the compile needed (up to
// kStageKeep), so the next compiles of strings as long allocate only their block.
void stage_reset() {
  ChunkHead* c = (ChunkHead*)g_stage.chunks;
  if (IW_DEBUG)
    for (ChunkHead* k = c; k; k = k->next) memset((u8*)(k + 1), 0xCD, k->size - sizeof(ChunkHead));
  if (c && !c->next) {
    g_stage.used = sizeof(ChunkHead);
    return;
  }
  usize want = min(g_stage.bytes, kStageKeep);
  classes_memory_free(&g_stage);
  g_stage.cap = max<usize>(want, 1024);
}

// Two walks over the set's graph in the same order: the first sizes the block, the second copies
// into it and points the copies at the copies.
struct Packer {
  struct Seen {
    const void* from;
    usize bytes;
    usize at;
  };
  HashMap<const void*, Seen> memo;
  u8* out = nullptr;  // null while sizing
  usize at = 0;
  Str src_from, src_to;

  // Places n objects at p (when p is staged): returns where they are and whether they are new
  // (their pointers to fix).
  template<typename T> T* place(const T* p, usize n, bool* fresh) {
    *fresh = false;
    if (!p || !n || !in_stage(p)) return (T*)p;
    usize bytes = n * sizeof(T);
    if (Seen* s = memo.find(p); s && s->bytes == bytes) return out ? (T*)(out + s->at) : (T*)p;
    at = align_up(at, alignof(T));
    memo.set(p, {p, bytes, at});
    *fresh = true;
    T* q = (T*)p;
    if (out) memcpy((void*)(out + at), (const void*)p, bytes), q = (T*)(out + at);
    at += bytes;
    return q;
  }
  template<typename T> void arr(const T*& p, usize n) {
    bool fresh;
    p = place(p, n, &fresh);
  }
  void str(Str& s) {
    if (!s.ptr || !in_stage(s.ptr)) return;
    if (s.ptr >= src_from.ptr && s.ptr + s.len() <= src_from.ptr + src_from.len()) {
      if (out) s = Str(src_to.ptr + (s.ptr - src_from.ptr), s.len());
      return;
    }
    // Copies are zero-terminated, as cls_str makes them.
    usize bytes = s.len() + 1;
    if (Seen* seen = memo.find(s.ptr); seen && seen->bytes == bytes) {
      if (out) s = Str((const char*)out + seen->at, s.len());
      return;
    }
    memo.set(s.ptr, {s.ptr, bytes, at});
    if (out) {
      memcpy(out + at, s.ptr, s.len());
      out[at + s.len()] = 0;
      s = Str((const char*)out + at, s.len());
    }
    at += bytes;
  }

  void color(ColorVal& c) {
    bool fresh;
    u32 n = c.kind == ColorKind::Mix ? 2 : 1;
    ColorVal* f = place(c.fallback, n, &fresh);
    c.fallback = f;
    if (fresh)
      for (u32 i = 0; i < n; i++) color(f[i]);
  }
  void expr(const Expr*& e) {
    bool fresh;
    Expr* x = place(e, 1, &fresh);
    e = x;
    if (fresh) expr(x->a), expr(x->b), expr(x->c);
  }
  void decl(Decl& d) {
    switch (d.kind) {
      case DeclKind::Color: color(d.color); break;
      case DeclKind::Expr: expr(d.expr); break;
      case DeclKind::Shadows: {
        bool fresh;
        ShadowLayer* l = place(d.shadows.layers, d.shadows.count, &fresh);
        d.shadows.layers = l;
        if (fresh)
          for (u32 i = 0; i < d.shadows.count; i++) color(l[i].color);
        break;
      }
      case DeclKind::Tracks: IW_ASSERT(!d.tracks || !in_stage(d.tracks)); break;  // interned
      case DeclKind::Text:
      case DeclKind::CssVar:
      case DeclKind::Composed: str(d.text); break;  // Composed: background-image's fallback text
      case DeclKind::Keyword:
        if (d.prop == Prop::ContainerType) str(d.text);  // the container's name
        break;
      default: break;
    }
  }
  void compound(Compound& c) {
    bool fresh;
    Cond* conds = place(c.conds, c.count, &fresh);
    c.conds = conds;
    if (fresh)
      for (u32 i = 0; i < c.count; i++) cond(conds[i]);
  }
  void cond(Cond& c) {
    str(c.name);
    str(c.value);
    bool fresh;
    SelList* l = place(c.list, 1, &fresh);
    c.list = l;
    if (!fresh) return;
    Complex* items = place(l->items, l->count, &fresh);
    l->items = items;
    if (!fresh) return;
    for (u32 i = 0; i < l->count; i++) {
      Complex& cx = items[i];
      Compound* parts = place(cx.parts, cx.count, &fresh);
      cx.parts = parts;
      if (fresh)
        for (u32 k = 0; k < cx.count; k++) compound(parts[k]);
      if (cx.count > 1) arr(cx.combs, cx.count - 1);
    }
  }
  void key(const VariantKey*& k) {
    bool fresh;
    VariantKey* v = place(k, 1, &fresh);
    k = v;
    if (!fresh) return;
    str(v->value);
    str(v->modifier);
    key(v->inner);
  }
  void rule(Rule& r) {
    compound(r.owner);
    arr(r.path_combs, r.path_len);
    bool fresh;
    Compound* path = place(r.path, r.path_len, &fresh);
    r.path = path;
    if (fresh)
      for (u32 h = 0; h < r.path_len; h++) compound(path[h]);
    const VariantKey** keys = place((const VariantKey**)r.variants, r.variant_count, &fresh);
    r.variants = keys;
    if (fresh)
      for (u32 i = 0; i < r.variant_count; i++) key(keys[i]);
    arr(r.prop_order, r.prop_order_count);
    str(r.name);
    Decl* decls = place(r.decls, r.decl_count, &fresh);
    r.decls = decls;
    if (fresh)
      for (u32 i = 0; i < r.decl_count; i++) decl(decls[i]);
  }
  void rules(const Rule*& p, u32 n) {
    bool fresh;
    Rule* r = place(p, n, &fresh);
    p = r;
    if (fresh)
      for (u32 i = 0; i < n; i++) rule(r[i]);
  }
  ClassSet* set(const ClassSet* from) {
    memo.clear();
    at = sizeof(ChunkHead);
    bool fresh;
    ClassSet* s = place(from, 1, &fresh);
    Str src = from->source;
    src_from = Str();  // the source itself is copied, then its slices rebased on the copy
    str(src);
    src_from = from->source;
    src_to = src;
    s->source = src_to;
    Str* tokens = place(s->tokens, s->token_count, &fresh);
    s->tokens = tokens;
    for (u32 i = 0; i < s->token_count; i++) str(tokens[i]);
    rules(s->rules, s->rule_count);
    rules(s->contrib, s->contrib_count);
    str(s->container_name);
    arr(s->var_reads, s->var_read_count);
    arr(s->contrib_var_reads, s->contrib_var_read_count);
    return s;
  }
};

// Copies a set compiled in the staging memory into a block of its own.
Packer g_packer;

ClassSet* pack_set(const ClassSet* staged) {
  Packer& p = g_packer;
  p.out = nullptr;
  p.set(staged);
  usize size = p.at;
  u8* block = (u8*)heap_alloc(size);
  p.out = block;
  ClassSet* set = p.set(staged);
  IW_ASSERT(p.at == size);
  ChunkHead* head = (ChunkHead*)block;
  head->next = nullptr;
  head->size = size;
  set->memory.chunks = block;
  set->memory.used = set->memory.cap = set->memory.bytes = size;
  return set;
}

// Compiled sets by class string, and the sweep epoch (ClassSet::used). Literals (Classes::hash)
// also go through a direct-mapped table by their address: a hit costs two compares, no hash and no
// string comparison.
struct LiteralSlot {
  const char* ptr = nullptr;
  u32 len = 0;
  ClassSet* set = nullptr;
};
struct SetCache {
  HashMap<Str, ClassSet*> map;
  u32 epoch = 1;
};

constinit LiteralSlot g_literals[256] = {};

SetCache& set_cache() {
  [[clang::no_destroy]] static constinit SetCache c;  // its sets stay reachable at exit (leak checkers)
  return c;
}

IW_NOINLINE ClassSet* compile_element_classes_miss(const char* ptr, u32 len, LiteralSlot* slot, bool report) {
  SetCache& c = set_cache();
  IW_ZONE("class compile");
  IW_ASSERT(g_target != &g_stage);
  ClassMemory* saved = classes_memory_target(&g_stage);
  ClassSet* set = pack_set(compile_set(Str(ptr, len)));
  classes_memory_target(saved);
  stage_reset();
  set->used = c.epoch;
  g_stats.bytes += set->memory.bytes;
  c.map.set(set->source, set);
  if (slot) *slot = {ptr, len, set};
  if (report && set->unknown && detail::unknown_class_logging()) detail::report_unknown_classes(set, {});
  return set;
}

IW_NOINLINE ClassSet* compile_element_classes_literal_miss(const char* ptr, u32 len, u32 hash, bool* fresh) {
  IW_ASSERT(hash != 0);
  SetCache& c = set_cache();
  LiteralSlot& slot = g_literals[hash & (IW_COUNT(g_literals) - 1)];
  if (ClassSet** hit = c.map.find(Str(ptr, len), hash)) {
    if (fresh) *fresh = false;
    (*hit)->used = c.epoch;
    slot = {ptr, len, *hit};
    return *hit;
  }
  if (fresh) *fresh = true;
  return compile_element_classes_miss(ptr, len, &slot, !fresh);
}

}  // namespace classes_impl

const ClassSet* detail::compile_element_classes(Classes classes, bool& fresh) {
  using namespace classes_impl;
  SetCache& c = set_cache();
  if (classes.hash) {
    LiteralSlot& slot = g_literals[classes.hash & (IW_COUNT(g_literals) - 1)];
    if (IW_LIKELY(slot.ptr == classes.ptr && slot.len == classes.len())) {
      fresh = false;
      slot.set->used = c.epoch;
      return slot.set;
    }
    return compile_element_classes_literal_miss(classes.ptr, (u32)classes.len(), classes.hash, &fresh);
  }
  if (ClassSet** hit = c.map.find(classes.str())) {
    fresh = false;
    (*hit)->used = c.epoch;
    return *hit;
  }
  fresh = true;
  return compile_element_classes_miss(classes.ptr, (u32)classes.len(), nullptr, false);
}

const ClassSet* classes_compile(Classes classes) {
  using namespace classes_impl;
  SetCache& c = set_cache();
  if (classes.hash) {
    LiteralSlot& slot = g_literals[classes.hash & (IW_COUNT(g_literals) - 1)];
    if (IW_LIKELY(slot.ptr == classes.ptr && slot.len == classes.len())) {
      slot.set->used = c.epoch;
      return slot.set;
    }
    return compile_element_classes_literal_miss(classes.ptr, (u32)classes.len(), classes.hash, nullptr);
  }
  if (ClassSet** hit = c.map.find(classes.str())) {
    (*hit)->used = c.epoch;
    return *hit;
  }
  return compile_element_classes_miss(classes.ptr, (u32)classes.len(), nullptr, true);
}

void classes_static_names(Array<Str>* out) {
  classes_impl::statics().index.each([&](const Str& name, u32) { out->push(name); });
}
bool detail::unknown_class_logging() { return classes_impl::g_log_unknown; }

// The nearest utility name to token (no variants), copied into saved; empty when none is within
// distance 2. Only bounded identifier-like tokens get suggestions: no quadratic time on arbitrary CSS.
static Str class_suggestion(Str token, char (&saved)[65]) {
  if (!token.len() || token.len() > 64) return {};
  Str best;
  u32 distance = 3;
  auto consider = [&](Str word) {
    if (word.len() > 64 || word.len() + 2 < token.len() || token.len() + 2 < word.len()) return;
    u32 row[65];
    for (u32 j = 0; j <= word.len(); j++) row[j] = j;
    for (u32 i = 1; i <= token.len(); i++) {
      u32 diag = row[0];
      row[0] = i;
      for (u32 j = 1; j <= word.len(); j++) {
        u32 prev = row[j];
        row[j] = min(diag + (word[j-1] != token[i-1]), min(prev, row[j-1]) + 1);
        diag = prev;
      }
    }
    u32 d = row[word.len()];
    if (d >= 3 || d > distance) return;
    if (d == distance) {
      int cmp = memcmp(word.ptr, best.ptr, min(word.len(), best.len()));
      if (cmp > 0 || (!cmp && word.len() >= best.len())) return;
    }
    memcpy(saved, word.ptr, word.len());
    best = Str(saved, word.len());
    distance = d;
  };
  classes_impl::statics().index.each([&](Str name, u32) { consider(name); });
  consider("typeset");
  constexpr Str prefixes[] = {"text-", "bg-", "border-", "fill-", "stroke-"};
  for (Str prefix : prefixes) {
    if (!starts_with(token, prefix)) continue;
    for (const ThemeToken& t : ui_tokens()) {
      String variable("--color-");
      variable.append(cstr(t.name));
      if (theme_variable(variable.str()).empty()) continue;
      String name(prefix);
      name.append(cstr(t.name));
      consider(name.str());
    }
  }
  return distance ? best : Str();
}

u32 detail::classes_suggest(Str token, char* out, u32 cap) {
  Str parts[25];
  u32 np = classes_impl::segment(token, ':', parts, 25);
  if (!np || np > 25 || !cap) return 0;
  Str base = parts[np - 1];
  bool bang_end = base.len() && base[base.len() - 1] == '!', bang_start = !bang_end && base.len() && base[0] == '!';
  if (bang_end) base = sub(base, 0, base.len() - 1);
  else if (bang_start) base = sub(base, 1);
  char saved[65];
  Str best = class_suggestion(base, saved);
  if (best.empty()) return 0;
  // The variants and the important mark stay as typed: only the utility is replaced.
  usize prefix = (usize)(base.ptr - token.ptr), suffix = bang_end ? 1 : 0;
  usize n = prefix + best.len() + suffix;
  if (n + 1 > cap) return 0;
  memcpy(out, token.ptr, prefix);
  memcpy(out + prefix, best.ptr, best.len());
  if (bang_end) out[prefix + best.len()] = '!';
  out[n] = 0;
  return (u32)n;
}

void detail::report_unknown_classes(const ClassSet* set, Str owner) {
  String msg("ui: ");
  if (!owner.empty()) { msg.append(owner); msg.append(": "); }
  msg.appendf("%u unknown class(es) in \"%.*s\":", (unsigned)set->unknown,
              (int)min<usize>(set->source.len(), 300), set->source.ptr);
  Str unknown[16];
  u32 n = min(classes_unknown(set, unknown, 16), 16u);
  for (u32 i = 0; i < n; i++) {
    msg.append(' ');
    msg.append(unknown[i]);
#if IW_DEBUG
    char suggestion[96];
    if (u32 len = detail::classes_suggest(unknown[i], suggestion, sizeof suggestion))
      msg.appendf(" (did you mean %.*s?)", (int)len, suggestion);
#endif
  }
  log_info("%s", msg.c_str());
}

void classes_retain(const ClassSet* set) { set->refs++; }

void classes_release(const ClassSet* set) {
  IW_ASSERT(set->refs > 0);
  set->refs--;
}

usize classes_sweep() {
  using namespace classes_impl;
  SetCache& c = set_cache();
  ArenaScope scope(scratch());
  ScratchArray<ClassSet*> dead;
  c.map.each([&](const Str&, ClassSet*& s) {
    if (s->refs == 0 && s->used != c.epoch) dead.push(s);
  });
  usize freed = 0;
  if (dead.len) memset(g_literals, 0, sizeof(g_literals));
  for (ClassSet* s : dead) {
    c.map.remove(s->source);
    g_stats.strings--;
    g_stats.rules -= s->rule_count + s->contrib_count;
    for (u32 i = 0; i < s->rule_count; i++) g_stats.decls -= s->rules[i].decl_count;
    for (u32 i = 0; i < s->contrib_count; i++) g_stats.decls -= s->contrib[i].decl_count;
    g_stats.unknown -= s->unknown;
    g_stats.ignored -= s->ignored;
    g_stats.unsupported -= s->unsupported;
    g_stats.freed++;
    ClassMemory mem = s->memory;  // the set lives in it
    g_stats.bytes -= mem.bytes;
    freed += mem.bytes;
    classes_memory_free(&mem);
  }
  // Compiles come in bursts: the next one allocates these again.
  classes_memory_free(&g_stage);
  g_packer.memo.release();
  // A table emptied by a burst of strings gives its memory back.
  if (c.map.cap > 64 && c.map.len * 8 < c.map.cap) {
    HashMap<Str, ClassSet*> smaller;
    smaller.reserve(c.map.len * 2);
    c.map.each([&](const Str& k, ClassSet*& s) { smaller.set(k, s); });
    c.map = move(smaller);
  }
  c.epoch++;
  return freed;
}

u32 classes_unknown(const ClassSet* set, Str* out, u32 max) {
  using namespace classes_impl;
  // Rechecking a known utility can build declarations (for example a custom property value).
  // Only token views into the retained set escape this pass.
  ClassMemory temporary{};
  ClassMemory* saved = classes_memory_target(&temporary);
  u32 n = 0;
  for (u32 i = 0; i < set->token_count; i++) {
    Str tok = set->tokens[i];
    if (tok == "typeset") continue;
    ArenaScope scope(scratch());
    Cand* c = arena_new<Cand>(scratch());
    Str parts[25];
    u32 np = segment(tok, ':', parts, 25);
    if (np > 25) {
      if (n < max) out[n] = tok;
      n++;
      continue;
    }
    c->variant_count = np - 1;
    for (u32 k = 0; k + 1 < np; k++) c->variants[k] = parts[k];
    Str base = parts[np - 1];
    if (base.len() && base[base.len() - 1] == '!') base = sub(base, 0, base.len() - 1);
    else if (base.len() && base[0] == '!') base = sub(base, 1);
    c->base = base;
    Out* o = arena_new<Out>(scratch());
    bool marker = base == "group" || base == "peer" || starts_with(base, "group/") || starts_with(base, "peer/") ||
                  base == "dark";
    bool known = compile_utility(*c, *o);
    if (known) {
      SelAlts alts;
      alts.init();
      alts.reset();
      for (u32 k = 0; k < c->variant_count && known; k++) {
        VariantKey key;
        known = apply_variant(c->variants[k], alts, &key);
      }
    }
    if (!known && !marker) {
      if (n < max) out[n] = tok;
      n++;
    }
  }
  classes_memory_target(saved);
  classes_memory_free(&temporary);
  return n;
}

ClassStats classes_stats() { return classes_impl::g_stats; }

void classes_set_log_unknown(bool on) { classes_impl::g_log_unknown = on; }

bool css_parse_color(Str css, ColorVal* out) { return classes_impl::parse_color_value(css, out); }

u16 color_exact_id(const f32 (&lab)[3]) {
  classes_impl::ExactColors& t = classes_impl::exact_colors();
  classes_impl::ExactOklab k;
  for (u32 i = 0; i < 3; i++) {
    if (!(lab[i] > -1e30f && lab[i] < 1e30f)) return 0;  // NaN or infinite
    k.lab[i] = lab[i] == 0 ? 0.0f : lab[i];
  }
  if (u16* id = t.ids.find(k)) return *id;
  if (t.colors.len == 0xFFFF) return 0;
  t.colors.push(k);
  return t.ids.get_or_add(k) = (u16)t.colors.len;
}

const f32* color_exact(u16 id) {
  classes_impl::ExactColors& t = classes_impl::exact_colors();
  IW_ASSERT(id > 0 && id <= t.colors.len);
  return t.colors[id - 1].lab;
}

i32 compare_rules(const Rule& a, const Rule& z) { return classes_impl::compare_utilities(a, z); }

const Expr* css_parse_length(Str css) {
  using namespace classes_impl;
  ArenaScope scope(scratch());
  const Expr* e = parse_expr(css);
  return e ? persist_expr(e) : nullptr;
}

bool css_parse_time(Str css, f32* ms) {
  using namespace classes_impl;
  Num n;
  if (!parse_num(trim(css), &n)) return false;
  if (n.unit == "ms") return (*ms = (f32)n.v), true;
  if (n.unit == "s") return (*ms = (f32)(n.v * 1000)), true;
  return false;
}

bool css_parse_easing(Str css, Easing* out) { return classes_impl::parse_easing(css, out); }

bool css_parse_angle(Str css, f32* deg) {
  f64 v;
  if (!classes_impl::parse_angle(css, &v)) return false;
  *deg = (f32)v;
  return true;
}

bool css_parse_ratio(Str css, f32* ratio) {
  using namespace classes_impl;
  Str parts[2];
  u32 n = segment(trim(css), '/', parts, 2);
  f64 a, b = 1;
  if (n > 2 || !parse_number(trim(parts[0]), &a) || (n == 2 && (!parse_number(trim(parts[1]), &b) || b == 0))) return false;
  *ratio = (f32)(a / b);
  return true;
}

}  // namespace iw::ui
