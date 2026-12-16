// Hand-written scanners share only byte operations and span output.
#include "text/syntax.h"

namespace iw::syntax {

struct StateBytes {
  u32 refs, size;
  const u8* bytes() const { return (const u8*)(this + 1); }
};
static void drop_bytes(StateBytes* p) {
  if (p && !__atomic_sub_fetch(&p->refs, 1u, __ATOMIC_ACQ_REL)) heap_free(p);
}
LineState::~LineState() { drop_bytes(spill); }
LineState::LineState(const LineState& o) : lo(o.lo), hi(o.hi), wrapper(o.wrapper), spill(o.spill) {
  if (spill) __atomic_add_fetch(&spill->refs, 1u, __ATOMIC_RELAXED);
}
LineState& LineState::operator=(const LineState& o) {
  if (this != &o) *this = LineState(o);
  return *this;
}
LineState::LineState(LineState&& o) : lo(o.lo), hi(o.hi), wrapper(o.wrapper), spill(o.spill) { o.spill = nullptr; }
LineState& LineState::operator=(LineState&& o) {
  if (this != &o) {
    drop_bytes(spill);
    lo = o.lo; hi = o.hi; wrapper = o.wrapper; spill = o.spill; o.spill = nullptr;
  }
  return *this;
}
bool LineState::operator==(const LineState& o) const {
  return lo == o.lo && hi == o.hi && wrapper == o.wrapper && (spill == o.spill ||
         (spill && o.spill && spill->size == o.spill->size && !memcmp(spill->bytes(), o.spill->bytes(), spill->size)));
}
static void save_bytes(LineState& state, const u8* bytes, u32 size) {
  auto* old = state.spill;
  if (old && size == old->size && !memcmp(old->bytes(), bytes, size)) return;
  auto* p = size ? (StateBytes*)heap_alloc(sizeof(StateBytes) + size) : nullptr;
  if (p) { p->refs = 1; p->size = size; memcpy(p + 1, bytes, size); }
  state.spill = p;
  drop_bytes(old);
}

namespace {
struct InkPair { u32 light, dark; u8 font = 0; };
// Light and dark code inks (normal-style comments, red keywords, navy/sky strings, blue
// constants/numbers/properties, purple entities/types/attributes, orange variables, green tags).
// Pinned by tests/test_themes.cpp (themes_code_inks_distinct, themes_code_ansi_hues).
constexpr InkPair kInk[] = {
    {0x24292e, 0xe1e4e8},                      // Text
    {0x6a737d, 0x6a737d},                      // Comment (normal style, no italic)
    {0xd73a49, 0xf97583},                      // Keyword
    {0x032f62, 0x9ecbff},                      // String
    {0x005cc5, 0x79b8ff},                      // Constant
    {0x6f42c1, 0xb392f0},                      // Entity
    {0xe36209, 0xffab70},                      // Variable
    {0x22863a, 0x85e89d},                      // Tag
    {0x032f62, 0xdbedff},                      // Regexp (normal style, no bold)
    {0x22863a, 0x85e89d, FontBold},            // RegexpEscape
    {0xb31d28, 0xfdaeb7, FontItalic},          // Invalid
    {0xb31d28, 0xfdaeb7},                      // Deleted
    {0x005cc5, 0x79b8ff, FontBold},            // Heading
    {0x24292e, 0xe1e4e8, FontBold},            // Bold
    {0x24292e, 0xe1e4e8, FontItalic},          // Italic
    {0x24292e, 0xe1e4e8, FontStrike},          // Strike
    {0x032f62, 0x9ecbff, FontUnderline},       // Link
    {0x032f62, 0xdbedff, FontUnderline},       // Url
    {0x6f42c1, 0xb392f0, FontBold},            // Range
    {0x6f42c1, 0xb392f0},                      // Type
    {0x005cc5, 0x79b8ff},                      // Property
    {0x24292e, 0xe1e4e8},                      // Punctuation
    {0x6f42c1, 0xb392f0},                      // Attribute
};
static_assert(IW_COUNT(kInk) == (u32)Tok::Count);
constexpr Theme code_theme(bool dark) {
  Theme t{};
  for (u32 i = 0; i < IW_COUNT(kInk); i++) {
    t.color[i] = rgb(dark ? kInk[i].dark : kInk[i].light);
    t.font[i] = kInk[i].font;
  }
  t.foreground = t.color[0];
  constexpr Tok terminal[] = {Tok::Text, Tok::Keyword, Tok::Tag, Tok::Variable, Tok::Constant, Tok::Entity, Tok::String, Tok::Comment};
  for (u32 i = 0; i < 16; i++) t.ansi[i] = t.color[(u32)terminal[i % 8]];
  return t;
}
}
constinit const Theme kCodeThemes[2] = {code_theme(false), code_theme(true)};
// Language names

namespace {

struct LangAlias {
  Str name;
  Lang lang;
};
constexpr LangAlias kLangAliases[] = {
    {"plaintext", Lang::Plain},  {"plain", Lang::Plain},      {"text", Lang::Plain},       {"txt", Lang::Plain},
    {"typescript", Lang::TypeScript}, {"ts", Lang::TypeScript}, {"mts", Lang::TypeScript}, {"cts", Lang::TypeScript},
    {"tsx", Lang::Tsx},          {"javascript", Lang::JavaScript}, {"js", Lang::JavaScript}, {"mjs", Lang::JavaScript},
    {"cjs", Lang::JavaScript},   {"node", Lang::JavaScript},  {"jsx", Lang::Jsx},          {"json", Lang::Json},
    {"jsonc", Lang::Json},       {"json5", Lang::Json},       {"jsonl", Lang::Json},       {"css", Lang::Css},
    {"scss", Lang::Css},         {"less", Lang::Css},         {"html", Lang::Html},        {"htm", Lang::Html},
    {"vue", Lang::Html},         {"svelte", Lang::Html},      {"xml", Lang::Xml},          {"svg", Lang::Xml},
    {"xhtml", Lang::Xml},        {"xsl", Lang::Xml},          {"plist", Lang::Xml},        {"markdown", Lang::Markdown},
    {"md", Lang::Markdown},      {"mdx", Lang::Markdown},     {"python", Lang::Python},    {"py", Lang::Python},
    {"python3", Lang::Python},   {"py3", Lang::Python},       {"bash", Lang::Shell},       {"sh", Lang::Shell},
    {"shell", Lang::Shell},      {"shellscript", Lang::Shell}, {"zsh", Lang::Shell},       {"ksh", Lang::Shell},
    {"console", Lang::Shell},    {"powershell", Lang::Shell},  {"pwsh", Lang::Shell},      {"ps1", Lang::Shell},
    {"bat", Lang::Shell},        {"batch", Lang::Shell},       {"cmd", Lang::Shell},       {"c", Lang::C},
    {"h", Lang::C},              {"cpp", Lang::Cpp},
    {"c++", Lang::Cpp},          {"cc", Lang::Cpp},           {"cxx", Lang::Cpp},          {"hpp", Lang::Cpp},
    {"hh", Lang::Cpp},           {"hxx", Lang::Cpp},          {"h++", Lang::Cpp},          {"rust", Lang::Rust},
    {"rs", Lang::Rust},          {"go", Lang::Go},            {"golang", Lang::Go},
    {"diff", Lang::Diff},        {"patch", Lang::Diff},
};

constexpr Str kLangNames[] = {"plaintext", "typescript", "tsx", "javascript", "jsx",  "json", "css",
                              "html",      "xml",        "markdown", "python", "bash", "c",    "cpp",
                              "rust",      "go",         "diff"};
static_assert(IW_COUNT(kLangNames) == (u32)Lang::Count);

}  // namespace

Lang lang_from_name(Str name) {
  // Trim, lowercase, and drop a leading dot (".ts" file extensions).
  while (name.len() && (name[0] == ' ' || name[0] == '\t')) name = sub(name, 1);
  while (name.len() && (name[name.len() - 1] == ' ' || name[name.len() - 1] == '\t')) name = {name.ptr, name.len() - 1};
  if (name.len() && name[0] == '.') name = sub(name, 1);
  char low[16];
  if (!name.len() || name.len() > sizeof low) return Lang::Plain;
  for (usize i = 0; i < name.len(); i++) low[i] = name[i] >= 'A' && name[i] <= 'Z' ? (char)(name[i] + 32) : name[i];
  Str l(low, name.len());
  for (const LangAlias& a : kLangAliases)
    if (a.name == l) return a.lang;
  return Lang::Plain;
}

Str lang_name(Lang lang) { return (u32)lang < (u32)Lang::Count ? kLangNames[(u32)lang] : Str("plaintext"); }
Str lang_label(Lang lang) {
  constexpr Str labels[] = {"Text","TypeScript","TSX","JavaScript","JSX","JSON","CSS","HTML","XML","Markdown",
                            "Python","Shell","C","C++","Rust","Go","Diff"};
  static_assert(IW_COUNT(labels) == (u32)Lang::Count);
  return (u32)lang < IW_COUNT(labels) ? labels[(u32)lang] : labels[0];
}

// ---------------------------------------------------------------------------------------------
// The line scanner

namespace {

IW_INLINE bool is_alpha(char c) { return (u8)((c | 0x20) - 'a') < 26; }
IW_INLINE bool is_digit(char c) { return (u8)(c - '0') < 10; }
IW_INLINE bool is_hex(char c) { return is_digit(c) || (u8)((c | 0x20) - 'a') < 6; }
IW_INLINE bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v'; }
IW_INLINE bool is_upper(char c) { return (u8)(c - 'A') < 26; }
IW_INLINE bool is_lower(char c) { return (u8)(c - 'a') < 26; }
// Identifier characters: ASCII letters, digits, _ and every byte of a non-ASCII character.
IW_INLINE bool is_word(char c) { return is_alpha(c) || is_digit(c) || c == '_' || (u8)c >= 0x80; }
IW_INLINE bool is_word_start(char c) { return is_alpha(c) || c == '_' || (u8)c >= 0x80; }

// A table of words (keywords, built-ins) with a small value each, hashed at compile time.
struct WordEntry {
  const char* word;
  u8 value;
};

constexpr u32 word_hash(const char* p, u32 n) {
  u32 h = 2166136261u;
  for (u32 i = 0; i < n; i++) h = (h ^ (u8)p[i]) * 16777619u;
  return h;
}
constexpr u32 cstr_len(const char* s) {
  u32 n = 0;
  while (s[n]) n++;
  return n;
}

template<u32 Slots> struct WordTable {
  static_assert((Slots & (Slots - 1)) == 0, "slots: a power of two");
  const char* words[Slots] = {};
  u8 lens[Slots] = {};
  u8 values[Slots] = {};

  // Value of a word, 0 when absent.
  IW_INLINE u8 find(const char* p, u32 n) const {
    if (n == 0 || n > 31) return 0;
    for (u32 h = word_hash(p, n) & (Slots - 1);; h = (h + 1) & (Slots - 1)) {
      if (!words[h]) return 0;
      if (lens[h] == n && memcmp(words[h], p, n) == 0) return values[h];
    }
  }
};

template<u32 Slots, usize N> consteval WordTable<Slots> make_words(const WordEntry (&entries)[N]) {
  static_assert(N * 2 <= Slots, "keep tables at most half full");
  WordTable<Slots> t;
  for (const WordEntry& e : entries) {
    u32 n = cstr_len(e.word);
    u32 h = word_hash(e.word, n) & (Slots - 1);
    while (t.words[h]) h = (h + 1) & (Slots - 1);
    t.words[h] = e.word;
    t.lens[h] = (u8)n;
    t.values[h] = e.value;
  }
  return t;
}

// Bytes a lookahead may scan: lookaheads stop there, so a line costs O(length) whatever it holds.
constexpr u32 kLookahead = 512;

// A LineState as one number, for the tokenizers' bit packing.
using St = unsigned __int128;
IW_INLINE St st_of(const LineState& s) { return (St)s.hi << 64 | s.lo; }

struct Lx {
  const char* s = nullptr;  // the line
  u32 n = 0;                // its length
  u32 i = 0;                // the scan position
  u32 base = 0;             // offset of the line in the output
  Array<Span>* out = nullptr;
  LineState* state = nullptr;

  IW_INLINE char at(u32 k) const { return k < n ? s[k] : 0; }
  IW_INLINE char c() const { return i < n ? s[i] : 0; }
  IW_INLINE char peek(u32 d = 1) const { return i + d < n ? s[i + d] : 0; }
  IW_INLINE bool eol() const { return i >= n; }
  IW_INLINE bool starts(u32 k, Str p) const { return k + p.len() <= n && memcmp(s + k, p.ptr, p.len()) == 0; }
  IW_INLINE bool starts(Str p) const { return starts(i, p); }
  IW_INLINE Str word_at(u32 from, u32 to) const { return Str(s + from, to - from); }

  // Coalesce contiguous categories without absorbing unclassified bytes.
  void emit(u32 from, u32 to, Tok t) {
    if (!out || t == Tok::Text || from >= to) return;
    if (out->len) {
      Span& last = out->data[out->len - 1];
      if (last.tok == t && last.to == base + from) {
        last.to = base + to;
        return;
      }
    }
    out->push(Span{base + from, base + to, t});
  }
  // Emits [from, i) and returns i.
  IW_INLINE void emit_to_here(u32 from, Tok t) { emit(from, i, t); }

  void skip_space() {
    while (i < n && is_space(s[i])) i++;
  }
  u32 next_nonspace(u32 k) const {
    while (k < n && is_space(s[k])) k++;
    return k;
  }
  // The end of the identifier starting at k.
  u32 word_end(u32 k) const {
    while (k < n && is_word(s[k])) k++;
    return k;
  }
  // A backslash escape at i (i at the backslash): its length (at least 1).
  u32 escape_len() const {
    if (i + 1 >= n) return 1;
    char e = s[i + 1];
    if (e == 'x') {
      u32 k = i + 2;
      while (k < n && k < i + 4 && is_hex(s[k])) k++;
      return k - i;
    }
    if (e == 'u') {
      if (at(i + 2) == '{') {
        u32 k = i + 3;
        while (k < n && is_hex(s[k])) k++;
        return (at(k) == '}' ? k + 1 : k) - i;
      }
      u32 k = i + 2;
      while (k < n && k < i + 6 && is_hex(s[k])) k++;
      return k - i;
    }
    if (e >= '0' && e <= '7') {
      u32 k = i + 1;
      while (k < n && k < i + 4 && s[k] >= '0' && s[k] <= '7') k++;
      return k - i;
    }
    // A whole UTF-8 character.
    u32 k = i + 2;
    if ((u8)e >= 0x80)
      while (k < n && ((u8)s[k] & 0xC0) == 0x80) k++;
    return k - i;
  }
};

// Common number scanner: digits, separators, a fraction, an exponent and letter suffixes, as one
// span of `tok` (the C family splits theirs: they scan themselves).
u32 scan_number_end(const Lx& lx, u32 k, bool underscores, bool quotes) {
  const char* s = lx.s;
  u32 n = lx.n;
  if (k + 1 < n && s[k] == '0' && (s[k + 1] | 0x20) == 'x') {
    k += 2;
    while (k < n && (is_hex(s[k]) || (underscores && s[k] == '_') || (quotes && s[k] == '\''))) k++;
    return k;
  }
  if (k + 1 < n && s[k] == '0' && ((s[k + 1] | 0x20) == 'b' || (s[k + 1] | 0x20) == 'o')) {
    k += 2;
    while (k < n && (is_digit(s[k]) || (underscores && s[k] == '_') || (quotes && s[k] == '\''))) k++;
    return k;
  }
  while (k < n && (is_digit(s[k]) || (underscores && s[k] == '_') || (quotes && s[k] == '\''))) k++;
  if (k < n && s[k] == '.' && (k + 1 >= n || is_digit(s[k + 1]) || !is_word_start(s[k + 1]))) {
    k++;
    while (k < n && (is_digit(s[k]) || (underscores && s[k] == '_'))) k++;
  }
  if (k < n && (s[k] | 0x20) == 'e' && (is_digit(lx.at(k + 1)) || ((lx.at(k + 1) == '+' || lx.at(k + 1) == '-') && is_digit(lx.at(k + 2))))) {
    k += 2;
    while (k < n && is_digit(s[k])) k++;
  }
  return k;
}

// ---------------------------------------------------------------------------------------------
// State packing helpers

// Inline frames fit in the scanner bits. Deeper frames are borrowed from the input snapshot
// until modified, then stored exactly in the next snapshot.
struct FrameStack {
  u8 frames[28];
  u32 depth = 0;
  u32 over = 0;
  Array<u8> extra;
  const u8* borrowed = nullptr;
  u32 cap = 0;
  u32 fbits = 4;

  // Bits used for a capacity.
  static constexpr u32 bits(u32 capacity, u32 frame_bits) { return 10 + frame_bits * capacity; }
  void load(St st, u32 shift, u32 capacity, u32 frame_bits, StateBytes* spill) {
    fbits = frame_bits;
    cap = min<u32>(capacity, 28);
    depth = min<u32>((u32)(st >> shift) & 31, cap);
    if (spill) { over = spill->size; borrowed = spill->bytes(); }
    u32 mask = (1u << fbits) - 1;
    for (u32 k = 0; k < depth; k++) frames[k] = (u8)((st >> (shift + 10 + fbits * k)) & mask);
  }
  St save(u32 shift) const {
    St st = (St)depth << shift;
    for (u32 k = 0; k < depth; k++) st |= (St)frames[k] << (shift + 10 + fbits * k);
    return st;
  }
  const u8* tail() const { return borrowed ? borrowed : extra.data; }
  void writable() {
    if (borrowed) { extra.append(borrowed, over); borrowed = nullptr; }
    extra.len = over;
  }
  IW_INLINE u8 top() const { return over ? tail()[over-1] : depth ? frames[depth - 1] : 0; }
  IW_INLINE void push(u8 f) {
    if (depth < cap && !over) frames[depth++] = f;
    else { writable(); extra.push(f); over++; }
  }
  IW_INLINE u8 pop() {
    if (over) {
      return tail()[--over];
    }
    return depth ? frames[--depth] : 0;
  }
  // A JSX opening tag becomes its child container at the closing angle.
  IW_INLINE void set_top(u8 f) {
    if (over) { writable(); extra[over-1] = f; }
    else if (depth) frames[depth - 1] = f;
  }
};

}  // namespace

// ---------------------------------------------------------------------------------------------
// JSON

namespace {

// State: 1 inside a block comment (JSONC).
St lex_json(Lx& lx, St st) {
  if (st == 1) {
    isize end = find(Str(lx.s, lx.n), Str("*/"));
    if (end < 0) {
      lx.emit(0, lx.n, Tok::Comment);
      return 1;
    }
    lx.i = (u32)end + 2;
    lx.emit(0, lx.i, Tok::Comment);
  }
  while (!lx.eol()) {
    char c = lx.c();
    u32 start = lx.i;
    if (c == '"') {
      // A key when a colon follows: support.type.property-name (escapes included).
      u32 k = lx.i + 1;
      while (k < lx.n && lx.s[k] != '"') k += lx.s[k] == '\\' ? 2 : 1;
      u32 end = min(k + 1, lx.n);
      bool key = lx.at(lx.next_nonspace(end)) == ':';
      if (key) {
        lx.emit(start, end, Tok::Property);
        lx.i = end;
        continue;
      }
      lx.i++;
      u32 run = start;
      while (lx.i < lx.n && lx.s[lx.i] != '"') {
        if (lx.s[lx.i] == '\\') {
          lx.emit(run, lx.i, Tok::String);
          u32 e = lx.i;
          lx.i += lx.escape_len();
          lx.emit(e, lx.i, Tok::Constant);
          run = lx.i;
        } else {
          lx.i++;
        }
      }
      if (lx.i < lx.n) lx.i++;
      lx.emit(run, lx.i, Tok::String);
    } else if (is_digit(c) || (c == '-' && is_digit(lx.peek()))) {
      lx.i = scan_number_end(lx, c == '-' ? lx.i + 1 : lx.i, false, false);
      lx.emit_to_here(start, Tok::Constant);
    } else if (is_word_start(c)) {
      lx.i = lx.word_end(lx.i);
      Str w = lx.word_at(start, lx.i);
      if (w == Str("true") || w == Str("false") || w == Str("null")) lx.emit_to_here(start, Tok::Constant);
    } else if (c == '/' && lx.peek() == '/') {
      lx.emit(start, lx.n, Tok::Comment);
      lx.i = lx.n;
    } else if (c == '/' && lx.peek() == '*') {
      isize end = find(Str(lx.s, lx.n), Str("*/"), lx.i + 2);
      if (end < 0) {
        lx.emit(start, lx.n, Tok::Comment);
        return 1;
      }
      lx.i = (u32)end + 2;
      lx.emit_to_here(start, Tok::Comment);
    } else {
      lx.i++;
    }
  }
  return 0;
}

// ---------------------------------------------------------------------------------------------
// Diff (unified and git diffs): one line at a time, no state.

St lex_diff(Lx& lx, St) {
  Str line(lx.s, lx.n);
  if (!lx.n) return 0;
  if (starts_with(line, "+++") ) {
    lx.emit(0, lx.n, Tok::Tag);
  } else if (starts_with(line, "---")) {
    lx.emit(0, lx.n, Tok::Deleted);
  } else if (starts_with(line, "@@")) {
    // The range up to the closing @@: bold; the rest (the enclosing function) stays plain.
    isize end = find(line, Str("@@"), 2);
    lx.emit(0, end < 0 ? lx.n : (u32)end + 2, Tok::Range);
  } else if (line[0] == '+' || line[0] == '>') {
    lx.emit(0, lx.n, Tok::Tag);
  } else if (line[0] == '-' || line[0] == '<') {
    lx.emit(0, lx.n, Tok::Deleted);
  } else if (starts_with(line, "diff ") || starts_with(line, "Index: ") || starts_with(line, "***")) {
    lx.emit(0, lx.n, Tok::Constant);
  }
  return 0;
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// JavaScript and JSX share a scanner. TypeScript without JSX treats
// <T>x as a type assertion.

namespace {

enum JsFrame : u8 {
  JfTop,       // statements outside brackets (never pushed)
  JfBlock,     // { } statements
  JfObject,    // { } object literal, import and export braces
  JfClass,     // { } class body
  JfTypeLit,   // { } interface body, object type
  JfEnum,      // { } enum body
  JfParen,     // ( ) expression, arguments
  JfParams,    // ( ) parameters
  JfBracket,   // [ ] array, index, computed key, tuple type
  JfPattern,   // { } [ ] destructuring in a declaration
  JfParamPat,  // { } [ ] destructuring in parameters
  JfTemplate,  // ` ` template text
  JfTmplExpr,  // ${ } in a template
  JfJsxTag,    // <tag ...> attributes
  JfJsxBody,   // children, between <tag> and </tag>
  JfJsxExpr,   // { } in JSX
  JfTernary,   // ? ... : (the then branch of a conditional, or of a conditional type)
  JfTypeArgs,  // < > in a type: type arguments
  JfGenerics,  // < > from an expression or a declaration: f<T>(), function f<T>, class A<T>
  JfControl, JfSingle, JfDouble, JfAttrSingle, JfAttrDouble,
};

enum JsWord : u8 {
  JwNone,
  JwKeyword,    // control flow
  JwExprKw,     // an expression follows (return, typeof, in...)
  JwConst,
  JwLet,        // let, var
  JwFunction,
  JwClass,
  JwInterface,
  JwType,
  JwEnum,
  JwNamespace,  // namespace, module
  JwNew,
  JwImport,
  JwExport,
  JwFrom,
  JwAs,         // as, satisfies
  JwExtends,
  JwImplements,
  JwModifier,   // public private protected static abstract declare override accessor readonly
  JwAsync,
  JwGetSet,
  JwOf,
  JwTypeOp,     // is keyof infer unique asserts
  JwLiteral,    // true false null undefined NaN Infinity
  JwThis,       // this super
  JwPrimitive,  // type names: string number...
  JwVoid,
  JwInstanceof,
  JwCase,       // case, default
  JwBreak,      // break, continue
};

constexpr WordEntry kJsWordList[] = {
    {"if", JwKeyword},         {"for", JwKeyword},         {"while", JwKeyword},      {"switch", JwKeyword},
    {"catch", JwKeyword},      {"try", JwKeyword},         {"finally", JwKeyword},    {"with", JwKeyword},
    {"debugger", JwKeyword},   {"return", JwExprKw},       {"throw", JwExprKw},       {"do", JwExprKw},
    {"else", JwExprKw},        {"typeof", JwExprKw},       {"delete", JwExprKw},      {"in", JwExprKw},
    {"await", JwExprKw},       {"yield", JwExprKw},        {"void", JwVoid},          {"instanceof", JwInstanceof},
    {"case", JwCase},          {"default", JwCase},        {"break", JwBreak},        {"continue", JwBreak},
    {"const", JwConst},        {"let", JwLet},             {"var", JwLet},            {"function", JwFunction},
    {"class", JwClass},        {"interface", JwInterface}, {"type", JwType},          {"enum", JwEnum},
    {"namespace", JwNamespace}, {"module", JwNamespace},   {"new", JwNew},            {"import", JwImport},
    {"export", JwExport},      {"from", JwFrom},           {"as", JwAs},              {"satisfies", JwAs},
    {"extends", JwExtends},    {"implements", JwImplements}, {"public", JwModifier},  {"private", JwModifier},
    {"protected", JwModifier}, {"static", JwModifier},     {"abstract", JwModifier},  {"declare", JwModifier},
    {"override", JwModifier},  {"accessor", JwModifier},   {"readonly", JwModifier},  {"async", JwAsync},
    {"get", JwGetSet},         {"set", JwGetSet},          {"of", JwOf},              {"is", JwTypeOp},
    {"keyof", JwTypeOp},       {"infer", JwTypeOp},        {"unique", JwTypeOp},      {"asserts", JwTypeOp},
    {"true", JwLiteral},       {"false", JwLiteral},       {"null", JwLiteral},       {"undefined", JwLiteral},
    {"NaN", JwLiteral},        {"Infinity", JwLiteral},    {"this", JwThis},          {"super", JwThis},
    {"string", JwPrimitive},   {"number", JwPrimitive},    {"boolean", JwPrimitive},  {"any", JwPrimitive},
    {"unknown", JwPrimitive},  {"never", JwPrimitive},     {"object", JwPrimitive},   {"symbol", JwPrimitive},
    {"bigint", JwPrimitive},
};
constexpr WordTable<256> kJsWords = make_words<256>(kJsWordList);

// Words with a color of their own in expressions (support.*).
bool js_support_constant(Str w) { return w == Str("JSON") || w == Str("Promise") || w == Str("exports"); }

bool all_caps(Str w) {
  if (w.len() < 2 || !is_upper(w[0])) return false;
  for (char ch : w)
    if (!is_upper(ch) && !is_digit(ch) && ch != '_' && ch != '$') return false;
  return true;
}

// State bits: comment (2), no expression may start (1), a type alias may continue with | or & (1),
// a type alias still expects its type (1), then the frames (5 bits each).
constexpr u32 kJsFrameShift = 6;
constexpr u32 kJsFrames = 22;
static_assert(kJsFrameShift + FrameStack::bits(kJsFrames,5) <= 128);

// ECMAScript whitespace on the non-ASCII path; the separators also end single-line comments.
static u32 js_space(const Lx& x, u32 i) {
  u8 a = (u8)x.at(i), b = (u8)x.at(i+1), c = (u8)x.at(i+2);
  if (a == 0xc2 && b == 0xa0) return 2;
  if ((a == 0xe2 && b == 0x80 && ((c >= 0x80 && c <= 0x8a) || c == 0xa8 || c == 0xa9 || c == 0xaf)) ||
      (a == 0xe2 && b == 0x81 && c == 0x9f) || (a == 0xe1 && b == 0x9a && c == 0x80) ||
      (a == 0xe3 && b == 0x80 && c == 0x80) || (a == 0xef && b == 0xbb && c == 0xbf)) return 3;
  return 0;
}

struct JsLex {
  Lx& lx;
  bool ts, jsx;
  FrameStack fs;
  u32 comment = 0;      // 1 block comment, 2 JSDoc
  bool expr_ok = true;  // an expression may start here: / is a regex, < may open JSX
  bool control_next = false;

  bool in_type = false;     // in a type annotation...
  bool type_fresh = false;  // ... that has no token yet (a { opens an object type)
  bool alias_type = false;  // ... the type of a type alias (it may continue on the next line)
  bool arrow_type = false;  // ... the return type of an arrow function (=> ends it)
  bool type_list = false;   // ... a list: commas separate types (tuples, type arguments)
  u32 type_depth = 0;       // the frame depth it started at
  bool member = false;      // at a key, member, binding or parameter start of the top frame
  bool stmt = true;         // at a statement start
  u8 decl = 0;              // 1 const, 2 let or var: declared names follow
  u32 decl_depth = 0;
  bool decl_name = false;   // the next identifier is a declared name
  bool entity_next = false;  // the next identifier names a function, class or type
  bool params_next = false;  // the next ( opens parameters
  u8 brace_next = 0;         // what the next { opens (JsFrame), 0: decided by context
  bool new_next = false;
  bool label_next = false;
  bool case_colon = false;   // the next : ends a case label
  bool colon_type = false;   // a : here starts a type annotation (after a name or parameters)
  bool arrow_ret = false;    // ... the return type of an arrow function
  bool heritage = false;     // after extends / implements in a class or interface header
  bool type_alias = false;   // after type X: the = starts the type
  bool type_params = false;  // after a declared name: a < opens type parameters
  bool import_stmt = false;  // in an import or export statement
  bool decorated = false;    // a decorator in a class body: a member follows
  u8 arrow_frame[32] = {};   // frames opened on this line: parameters of an arrow function
  // The type annotation a frame opened on this line interrupted, back when the frame closes
  // (Readonly<{ a: T }>: after the object type, the arguments go on). Only the entries of
  // saved_mask are set (no per line initialization).
  struct TypeSave {
    bool in_type, alias, arrow, list;
    u32 depth;
  };
  TypeSave saved[32];
  u32 saved_mask = 0;

  JsLex(Lx& l, bool t, bool j) : lx(l), ts(t), jsx(j) {}

  IW_INLINE u8 top() const { return fs.top(); }
  IW_INLINE u32 depth() const { return fs.depth + fs.over; }

  static constexpr Tok punct_tok() { return Tok::Text; }
  static constexpr Tok var_tok() { return Tok::Variable; }

  void push(u8 f) {
    u32 d = depth();
    if (d < 32) {
      saved[d] = {in_type, alias_type, arrow_type, type_list, type_depth};
      saved_mask |= 1u << d;
    }
    fs.push(f);
    in_type = false;
    type_fresh = false;
    alias_type = arrow_type = type_list = false;
    member = f == JfObject || f == JfClass || f == JfTypeLit || f == JfEnum || f == JfParams || f == JfPattern ||
             f == JfParamPat;
    stmt = f == JfBlock;
  }
  u8 pop() {
    u8 f = fs.pop();
    u32 d = depth();
    bool valid = d < 32 && ((saved_mask >> d) & 1);
    TypeSave sv = valid ? saved[d] : TypeSave{};
    if (d < 32) saved_mask &= ~(1u << d);
    u8 t = top();
    in_type = valid && sv.in_type;
    type_fresh = false;
    alias_type = in_type && sv.alias;
    arrow_type = in_type && sv.arrow;
    type_list = in_type && sv.list;
    type_depth = in_type ? sv.depth : 0;
    if (!valid && (f == JfTypeArgs || t == JfTypeArgs || t == JfGenerics)) {
      // Opened on an earlier line: after type arguments, or back inside them, it is a type.
      in_type = true;
      type_depth = depth();
      type_list = t == JfTypeArgs || t == JfGenerics;
    }
    member = false;
    stmt = false;
    if (f == JfBlock && (t == JfClass)) member = true;
    if (f == JfBlock && (t == JfBlock || t == JfTop)) stmt = true;
    return f;
  }

  void leave_type() {
    in_type = false;
    type_fresh = false;
    alias_type = false;
    arrow_type = false;
    type_list = false;
  }
  // Conditionals a closer ends unfinished (a ? b without its : before a ) or ;).
  void close_ternaries() {
    for (u32 k = 0; k < 32 && depth() && top() == JfTernary; k++) pop();
  }
  void enter_type() {
    in_type = true;
    type_fresh = true;
    alias_type = false;
    arrow_type = false;
    type_list = false;
    type_depth = depth();
  }
  // < opening type arguments (in a type) or generics (a call's, a declaration's type parameters).
  void open_angle(u32 a, Tok pt, u8 kind) {
    lx.i++;
    lx.emit(a, lx.i, pt);
    push(kind);
    enter_type();
    type_list = true;
  }

  // The ) matching the ( at k on this line, or n. Lookaheads stop after kLookahead bytes, so a
  // line costs O(length) whatever it holds.
  u32 close_paren(u32 k) const {
    u32 d = 0;
    u32 end = min(lx.n, k + kLookahead);
    for (; k < end; k++) {
      char ch = lx.s[k];
      if (ch == '(' || ch == '[' || ch == '{') d++;
      else if (ch == ')' || ch == ']' || ch == '}') {
        if (--d == 0) return k;
      } else if (ch == '"' || ch == '\'' || ch == '`') {
        char q = ch;
        for (k++; k < end && lx.s[k] != q; k++)
          if (lx.s[k] == '\\') k++;
      }
    }
    return lx.n;
  }
  // Whether the ( at k starts arrow function parameters: (...) =>, or (...): T => in TypeScript.
  bool arrow_params(u32 k) const {
    u32 e = close_paren(k);
    if (e >= lx.n) return false;
    u32 m = lx.next_nonspace(e + 1);
    if (lx.starts(m, "=>")) return true;
    if (!ts || lx.at(m) != ':') return false;
    // A return type: an arrow before anything that ends it.
    u32 end = min(lx.n, m + kLookahead);
    for (u32 d = 0; m < end; m++) {
      char ch = lx.s[m];
      if (ch == '(' || ch == '[' || ch == '{' || ch == '<') d++;
      else if (ch == ')' || ch == ']' || ch == '}' || (ch == '>' && lx.at(m - 1) != '=')) {
        if (d == 0) return false;
        d--;
      } else if (ch == '=' && lx.at(m + 1) == '>' && d == 0) {
        return true;
      } else if ((ch == ';' || ch == ',' || ch == '=') && d == 0) {
        return false;
      }
    }
    return false;
  }
  // Generic arguments then a call: <...>( at k.
  bool generic_call(u32 k) const {
    u32 d = 0;
    u32 end = min(lx.n, k + kLookahead);
    for (; k < end; k++) {
      char ch = lx.s[k];
      if (ch == '<') d++;
      else if (ch == '>') {
        if (--d == 0) {
          u32 m = lx.next_nonspace(k + 1);
          return lx.at(m) == '(' || lx.at(m) == '`';
        }
      } else if (!(is_word(ch) || is_space(ch) || ch == ',' || ch == '.' || ch == '[' || ch == ']' || ch == '|' ||
                   ch == '&' || ch == '"' || ch == '\'' || ch == '{' || ch == '}' || ch == ':' || ch == ';' || ch == '?')) {
        return false;
      }
    }
    return false;
  }
  // A function after the = at k: function, async, an arrow (x =>, (...) =>, <T>(...) =>).
  bool function_value(u32 k) const {
    k = lx.next_nonspace(k + 1);
    if (lx.starts(k, "async") && !is_word(lx.at(k + 5))) k = lx.next_nonspace(k + 5);
    if (lx.starts(k, "function") && !is_word(lx.at(k + 8))) return true;
    if (lx.at(k) == '(') return arrow_params(k);
    if (lx.at(k) == '<' && ts) {
      u32 d = 0;
      for (u32 end = min(lx.n, k + kLookahead); k < end; k++) {
        if (lx.s[k] == '<') d++;
        else if (lx.s[k] == '>' && --d == 0) break;
      }
      k = lx.next_nonspace(k + 1);
      return lx.at(k) == '(' && arrow_params(k);
    }
    if (is_word_start(lx.at(k)) || lx.at(k) == '$') {
      u32 e = lx.next_nonspace(word_end_js(k));
      return lx.starts(e, "=>");
    }
    return false;
  }
  // A function type after the : at k ((...) => or new (...) =>).
  bool function_type(u32 k) const {
    k = lx.next_nonspace(k + 1);
    if (lx.at(k) == '<') return true;
    return lx.at(k) == '(' && lx.starts(lx.next_nonspace(close_paren(k) + 1), "=>");
  }
  u32 word_end_js(u32 k) const {
    while (k < lx.n && (is_word(lx.s[k]) || lx.s[k] == '$') && ((u8)lx.s[k] < 128 || !js_space(lx,k))) k++;
    return k;
  }

  // ---- Scanning

  void line();
  void code();
  void word();
  void string(char q, bool resume = false);
  void template_text();
  void regex();
  void number();
  void block_comment();
  void jsx_open();
  void jsx_tag();
  void jsx_body();
  void jsx_name(u32 from, u32 to) {
    Str w = lx.word_at(from, to);
    bool component = w.len() && (is_upper(w[0]) || find(w, '.') >= 0);
    lx.emit(from, to, component ? Tok::Entity : Tok::Tag);
  }
};

void JsLex::block_comment() {
  // From i (inside the comment) to */ or the end of the line. JSDoc tags: @tag {type} name.
  u32 start = lx.i;
  while (lx.i < lx.n) {
    if (lx.s[lx.i] == '*' && lx.peek() == '/') {
      lx.i += 2;
      lx.emit_to_here(start, Tok::Comment);
      comment = 0;
      return;
    }
    if (comment == 2 && lx.s[lx.i] == '@' && is_alpha(lx.peek()) && (lx.i == 0 || !is_word(lx.s[lx.i - 1]))) {
      lx.emit(start, lx.i, Tok::Comment);
      u32 t = lx.i;
      lx.i = lx.word_end(lx.i + 1);
      Str tag = lx.word_at(t + 1, lx.i);
      lx.emit_to_here(t, Tok::Keyword);
      lx.skip_space();
      if (lx.c() == '{') {
        u32 b = lx.i;
        u32 d = 0;
        while (lx.i < lx.n) {
          char ch = lx.s[lx.i++];
          if (ch == '{') d++;
          else if (ch == '}' && --d == 0) break;
        }
        lx.emit_to_here(b, Tok::Entity);
        lx.skip_space();
      }
      bool named = tag == Str("param") || tag == Str("arg") || tag == Str("argument") || tag == Str("property") ||
                   tag == Str("prop") || tag == Str("template") || tag == Str("typedef") || tag == Str("callback");
      if (named && (is_word_start(lx.c()) || lx.c() == '[')) lx.i = lx.word_end(lx.i + 1);  // the name: plain
      start = lx.i;
      continue;
    }
    lx.i++;
  }
  lx.emit(start, lx.n, Tok::Comment);
}

void JsLex::string(char q, bool resume) {
  u32 run = lx.i;
  if (!resume) lx.i++;
  bool continued = false;
  while (lx.i < lx.n && lx.s[lx.i] != q) {
    if (lx.s[lx.i] == '\\') {
      lx.emit(run, lx.i, Tok::String);
      u32 e = lx.i;
      continued = e+1 == lx.n;
      lx.i += lx.escape_len();
      lx.emit_to_here(e, Tok::Constant);
      run = lx.i;
    } else {
      lx.i++;
    }
  }
  if (lx.i < lx.n) lx.i++;
  if (continued && !resume) push(q == '"' ? JfDouble : JfSingle);
  if (!continued && resume) pop();
  lx.emit_to_here(run, Tok::String);
  expr_ok = false;
}

void JsLex::template_text() {
  u32 run = lx.i;
  while (lx.i < lx.n) {
    char ch = lx.s[lx.i];
    if (ch == '\\') {
      lx.emit(run, lx.i, Tok::String);
      u32 e = lx.i;
      lx.i += lx.escape_len();
      lx.emit_to_here(e, Tok::Constant);
      run = lx.i;
    } else if (ch == '`') {
      lx.i++;
      lx.emit_to_here(run, Tok::String);
      pop();
      expr_ok = false;
      return;
    } else if (ch == '$' && lx.peek() == '{') {
      lx.i += 2;
      lx.emit_to_here(run, Tok::String);
      push(JfTmplExpr);
      expr_ok = true;
      return;
    } else {
      lx.i++;
    }
  }
  lx.emit_to_here(run, Tok::String);
}

void JsLex::regex() {
  u32 start = lx.i++;
  lx.emit(start, lx.i, Tok::String);
  bool in_class = false;
  while (lx.i < lx.n) {
    char ch = lx.s[lx.i];
    u32 k = lx.i;
    if (ch == '\\') {
      char e = lx.peek();
      lx.i += lx.escape_len();
      Tok t = Tok::RegexpEscape;
      if (e == 'd' || e == 'D' || e == 'w' || e == 'W' || e == 's' || e == 'S') t = Tok::Constant;
      else if (!in_class && (e == 'b' || e == 'B')) t = Tok::Keyword;
      else if (!in_class && e >= '1' && e <= '9') t = Tok::Keyword;
      lx.emit(k, lx.i, t);
      continue;
    }
    if (in_class) {
      lx.i++;
      if (ch == ']') in_class = false;
      if (ch == '^' && lx.at(k - 1) == '[') lx.emit(k, lx.i, Tok::Keyword);
      else lx.emit(k, lx.i, Tok::Constant);
      continue;
    }
    if (ch == '/') {
      lx.i++;
      lx.emit(k, lx.i, Tok::String);
      u32 f = lx.i;
      while (lx.i < lx.n && is_alpha(lx.s[lx.i])) lx.i++;
      lx.emit(f, lx.i, Tok::Keyword);
      expr_ok = false;
      return;
    }
    lx.i++;
    if (ch == '(' && lx.c() == '?') {
      // A group's (?: (?= (?! (?<= (?<! (?<name>: part of the group.
      lx.i++;
      if (lx.c() == '<' && lx.peek() != '=' && lx.peek() != '!') {
        while (lx.i < lx.n && lx.s[lx.i] != '>') lx.i++;
        if (lx.i < lx.n) lx.i++;
      } else {
        if (lx.c() == '<') lx.i++;
        if (lx.i < lx.n) lx.i++;
      }
      lx.emit(k, lx.i, Tok::Regexp);
    } else if (ch == '[') {
      in_class = true;
      lx.emit(k, lx.i, Tok::Constant);
    } else if (ch == '|' || ch == '^' || ch == '$' || ch == '*' || ch == '+' || ch == '?') {
      lx.emit(k, lx.i, Tok::Keyword);
    } else if (ch == '{' && is_digit(lx.c())) {
      while (lx.i < lx.n && (is_digit(lx.s[lx.i]) || lx.s[lx.i] == ',')) lx.i++;
      if (lx.c() == '}') lx.i++;
      lx.emit(k, lx.i, Tok::Keyword);
    } else if (ch == '.') {
      lx.emit(k, lx.i, Tok::Constant);
    } else {
      lx.emit(k, lx.i, Tok::Regexp);
    }
  }
  expr_ok = false;
}

// Whether the / at i starts a regex that ends on this line.
static bool js_regex_closes(const Lx& lx, u32 k) {
  bool cls = false;
  for (u32 end = min(lx.n, k + kLookahead), k1 = k + 1; k1 < end; k1++) {
    char ch = lx.s[k1];
    if (ch == '\\') k1++;
    else if (ch == '[') cls = true;
    else if (ch == ']') cls = false;
    else if (ch == '/' && !cls) return true;
  }
  return false;
}

// Whether the < at k opens the type parameters of a generic arrow function: <T,> or <T extends U>,
// and <T>( in TypeScript without JSX.
static bool js_generic_params(const Lx& lx, u32 k, bool jsx) {
  u32 end = min(lx.n, k + kLookahead);
  u32 m = k + 1;
  while (m < end && (is_word(lx.s[m]) || lx.s[m] == '$')) m++;
  if (m == k + 1) return false;
  m = lx.next_nonspace(m);
  if (m >= end) return false;
  if (lx.at(m) == ',') return true;
  if (lx.at(m) == '=') {
    u32 level = 1;
#ifdef IW_TEST_SYNTAX_GENERIC_SCAN
    u32 start = m + 1;
#endif
    for (++m; m < end && level; m++) {
      if (lx.at(m) == '<') level++;
      else if (lx.at(m) == '>') level--;
    }
#ifdef IW_TEST_SYNTAX_GENERIC_SCAN
    IW_TEST_SYNTAX_GENERIC_SCAN(m - start);
#endif
    return !level && lx.at(lx.next_nonspace(m)) == '(';
  }
  if (lx.starts(m, "extends") && !is_word(lx.at(m + 7))) return true;
  if (!jsx && lx.at(m) == '>') return lx.at(lx.next_nonspace(m + 1)) == '(';
  return false;
}

void JsLex::number() {
  u32 start = lx.i;
  lx.i = scan_number_end(lx, lx.i, true, false);
  lx.emit_to_here(start, Tok::Constant);
  if (lx.c() == 'n') {
    lx.emit(lx.i, lx.i + 1, Tok::Keyword);
    lx.i++;
  }
  expr_ok = false;
  member = false;
  colon_type = false;
}

void JsLex::jsx_open() {
  // At <: an element or a fragment.
  lx.emit(lx.i, lx.i + 1, punct_tok());
  lx.i++;
  if (lx.c() == '>') {
    lx.i++;
    push(JfJsxBody);
    return;
  }
  u32 a = lx.i;
  while (lx.i < lx.n && (is_word(lx.s[lx.i]) || lx.s[lx.i] == '.' || lx.s[lx.i] == '-' || lx.s[lx.i] == ':' || lx.s[lx.i] == '$'))
    lx.i++;
  jsx_name(a, lx.i);
  push(JfJsxTag);
}

void JsLex::jsx_tag() {
  // Attributes until > (children follow) or /> (the element ends).
  while (lx.i < lx.n) {
    char ch = lx.s[lx.i];
    if (is_space(ch)) {
      lx.i++;
    } else if (ch == '/' && lx.peek() == '>') {
      lx.i += 2;
      pop();
      expr_ok = false;
      return;
    } else if (ch == '>') {
      lx.i++;
      fs.set_top(JfJsxBody);
      return;
    } else if (ch == '{') {
      lx.i++;
      push(JfJsxExpr);
      expr_ok = true;
      return;
    } else if (ch == '"' || ch == '\'') {
      u32 a = lx.i++;
      while (lx.i < lx.n && lx.s[lx.i] != ch) lx.i++;
      if (lx.i < lx.n) lx.i++;
      else push(ch == '"' ? JfAttrDouble : JfAttrSingle);
      lx.emit_to_here(a, Tok::String);
    } else if (ch == '=') {
      lx.emit(lx.i, lx.i + 1, Tok::Keyword);
      lx.i++;
    } else if (is_word_start(ch) || ch == '$') {
      u32 a = lx.i;
      while (lx.i < lx.n && (is_word(lx.s[lx.i]) || lx.s[lx.i] == '-' || lx.s[lx.i] == ':' || lx.s[lx.i] == '.' || lx.s[lx.i] == '$'))
        lx.i++;
      lx.emit_to_here(a, Tok::Attribute);
    } else if (ch == '/' && lx.peek() == '/') {
      lx.emit(lx.i, lx.n, Tok::Comment);
      lx.i = lx.n;
    } else if (ch == '/' && lx.peek() == '*') {
      comment = 1;
      u32 a = lx.i;
      lx.i += 2;
      lx.emit(a, lx.i, Tok::Comment);
      block_comment();
      if (comment) return;
    } else {
      lx.i++;
    }
  }
}

void JsLex::jsx_body() {
  // Children: text, {expressions}, elements, the closing tag.
  u32 run = lx.i;
  while (lx.i < lx.n) {
    char ch = lx.s[lx.i];
    if (ch == '{') {
      lx.i++;
      push(JfJsxExpr);
      expr_ok = true;
      return;
    }
    if (ch == '&') {
      u32 k = lx.i + 1;
      if (lx.at(k) == '#') k++;
      while (k < lx.n && is_word(lx.s[k])) k++;
      if (k > lx.i + 1 && lx.at(k) == ';') {
        lx.emit(lx.i, k + 1, Tok::Constant);
        lx.i = k + 1;
        continue;
      }
      lx.i++;
      continue;
    }
    if (ch == '<' && lx.peek() == '/') {
      lx.i += 2;
      u32 a = lx.i;
      while (lx.i < lx.n && (is_word(lx.s[lx.i]) || lx.s[lx.i] == '.' || lx.s[lx.i] == '-' || lx.s[lx.i] == ':' || lx.s[lx.i] == '$'))
        lx.i++;
      if (lx.i > a) jsx_name(a, lx.i);
      lx.skip_space();
      if (lx.c() == '>') lx.i++;
      pop();
      expr_ok = false;
      (void)run;
      return;
    }
    if (ch == '<' && (is_word_start(lx.peek()) || lx.peek() == '>')) {
      jsx_open();
      return;
    }
    lx.i++;
  }
}

void JsLex::word() {
  type_params = false;
  u32 a = lx.i;
  if (lx.c() == '#') lx.i++;
  lx.i = word_end_js(lx.i);
  u32 b = lx.i;
  Str w = lx.word_at(a, b);
  u32 m = lx.next_nonspace(b);
  char nc = lx.at(m);
  bool call = nc == '(' || (nc == '?' && lx.at(m + 1) == '.' && lx.at(m + 2) == '(') || nc == '`' ||
              (nc == '<' && generic_call(m));
  // After a member access dot (a?.b, a. b), not a spread (...b).
  u32 p = a;
  while (p > 0 && is_space(lx.s[p - 1])) p--;
  bool after_dot = p > 0 && lx.s[p - 1] == '.' && !(p > 2 && lx.s[p - 2] == '.' && lx.s[p - 3] == '.');
  u8 kw = after_dot ? (u8)JwNone : kJsWords.find(w.ptr, (u32)w.len());
  control_next = kw == JwKeyword && (w == Str("if") || w == Str("while") || w == Str("for") ||
                                    w == Str("switch") || w == Str("with") || w == Str("catch"));
  u8 f0 = top();
  bool was_colon_type = colon_type;
  colon_type = false;
  Tok tok = Tok::Text;
  bool was_member = member;
  member = false;
  bool was_stmt = stmt;
  stmt = false;
  expr_ok = false;

  // Contextual keywords that are names here.
  if (kw) {
    bool name_follows = is_word_start(nc) || nc == '$' || nc == '#' || nc == '{' || nc == '[' || nc == '*' || nc == '"' || nc == '\'';
    switch (kw) {
      case JwType:
        if (!(name_follows && (was_stmt || top() == JfObject || top() == JfTop || top() == JfBlock))) kw = JwNone;
        break;
      case JwNamespace:
        if (!(name_follows || nc == '"' || nc == '\'')) kw = JwNone;
        if (kw && w == Str("module") && nc == '.') kw = JwNone;
        break;
      case JwFrom:
      case JwOf:
        if (!(nc == '"' || nc == '\'' || name_follows || nc == '(' || nc == '[')) kw = JwNone;
        break;
      case JwAs:
        if (!(name_follows || nc == '(')) kw = JwNone;
        break;
      case JwModifier:
      case JwGetSet:
        if (!(name_follows || nc == '#')) kw = JwNone;
        break;
      case JwAsync:
        if (!(name_follows || nc == '(' || nc == '*')) kw = JwNone;
        break;
      case JwTypeOp:
        if (!in_type && !(w == Str("is") && was_colon_type)) kw = JwNone;
        if (w == Str("is") && !name_follows) kw = JwNone;
        if (in_type && !name_follows && nc != '(' && nc != '[') kw = JwNone;
        break;
      case JwPrimitive:
        if (!in_type) kw = JwNone;
        break;
      case JwInterface:
      case JwEnum:
      case JwImplements:
        if (!name_follows) kw = JwNone;
        break;
      default: break;
    }
    if (!ts && (kw == JwInterface || kw == JwType || kw == JwEnum || kw == JwImplements || kw == JwPrimitive ||
                kw == JwTypeOp || (kw == JwModifier && w != Str("static")) || kw == JwNamespace))
      kw = JwNone;
    // Member names that are keywords: { default: 1 }, class { delete() {} }.
    if (kw && kw != JwLiteral && kw != JwThis && (nc == ':' && !in_type) && (top() == JfObject || top() == JfTypeLit || top() == JfPattern))
      kw = JwNone;
    if (kw && kw != JwLiteral && kw != JwThis && nc == '(' && was_member && (top() == JfClass || top() == JfObject || top() == JfTypeLit) &&
        kw != JwAsync)
      kw = JwNone;
  }

  if (kw == JwLiteral || kw == JwThis) {
    lx.emit(a, b, Tok::Constant);
    if (in_type) type_fresh = false;
    if (kw == JwThis && (top() == JfParams) && was_member) colon_type = true;
    return;
  }
  if (in_type && kw != JwFunction && kw != JwNew) {
    if (kw == JwPrimitive || kw == JwVoid) tok = Tok::Type;
    else if (kw == JwTypeOp || kw == JwModifier || kw == JwExtends || kw == JwExprKw || kw == JwAs) tok = Tok::Keyword;
    else if (kw == JwConst) tok = Tok::Keyword;
    else if (!kw && lx.starts(m, "is") && !is_word(lx.at(m + 2))) tok = var_tok();  // x is T: a parameter
    else tok = Tok::Type;
    if (kw == JwExtends || kw == JwTypeOp || kw == JwExprKw) expr_ok = true;
    lx.emit(a, b, tok);
    type_fresh = false;
    return;
  }
  if (kw) {
    lx.emit(a, b, Tok::Keyword);
    expr_ok = true;
    switch (kw) {
      case JwConst:
        if (nc == '{' || nc == '[' || is_word_start(nc) || nc == '$') {
          decl = 1;
          decl_depth = depth();
          decl_name = true;
        }
        break;
      case JwLet:
        decl = 2;
        decl_depth = depth();
        decl_name = true;
        break;
      case JwFunction:
        entity_next = true;
        params_next = true;
        break;
      case JwClass:
        entity_next = true;
        brace_next = JfClass;
        break;
      case JwInterface:
        entity_next = true;
        brace_next = JfTypeLit;
        break;
      case JwType:
        // type X = ...; import { type X } and import type { X } name plain types.
        if (is_word_start(nc) && !import_stmt && !(f0 == JfObject && was_member)) {
          entity_next = true;
          type_alias = true;
        }
        member = was_member;
        break;
      case JwEnum:
        entity_next = true;
        brace_next = JfEnum;
        break;
      case JwNamespace:
        entity_next = true;
        brace_next = JfBlock;
        break;
      case JwNew:
        new_next = true;
        break;
      case JwExtends:
      case JwImplements:
        heritage = true;
        break;
      case JwAs:
        if (!import_stmt) enter_type();
        break;
      case JwInstanceof:
        new_next = true;
        break;
      case JwModifier:
      case JwGetSet:
      case JwAsync:
        member = was_member;
        break;
      case JwCase:
        case_colon = true;
        break;
      case JwBreak:
        label_next = true;
        break;
      case JwImport:
      case JwExport:
        import_stmt = true;
        break;
      default: break;
    }
    return;
  }

  // Names.
  if (after_dot) {
    // A method call, or a property a function is assigned to (el.onclick = () => ...).
    if (call || (nc == '=' && lx.at(m + 1) != '=' && function_value(m))) tok = Tok::Entity;
    else if (all_caps(w) || w == Str("length") || w == Str("exports")) tok = Tok::Constant;
    if (heritage || new_next) {
      tok = Tok::Entity;
      type_params = ts;
    }
    lx.emit(a, b, tok);
    return;
  }
  u8 f = top();
  bool binding = was_member && (f == JfParams || f == JfParamPat);
  if (label_next) {
    label_next = false;
    lx.emit(a, b, Tok::Entity);
    return;
  }
  if (entity_next || heritage) {
    // A function, class, interface, type, enum or namespace name; or a class it extends.
    lx.emit(a, b, Tok::Entity);
    type_params = ts;
    entity_next = false;
    return;
  }
  if (new_next) {
    new_next = false;
    lx.emit(a, b, w == Str("Promise") ? Tok::Constant : Tok::Entity);
    return;
  }
  if (decl_name && !(f == JfPattern)) {
    decl_name = false;
    bool fn = nc == '=' && lx.at(m + 1) != '=' && function_value(m);
    if (!fn && ts && nc == ':' && function_type(m)) fn = false;
    lx.emit(a, b, fn ? Tok::Entity : decl == 1 ? Tok::Constant : Tok::Text);
    colon_type = ts;
    return;
  }
  if (f == JfPattern && was_member) {
    // A destructured name, or a property key before its binding (variable.object.property).
    if (nc == ':') tok = var_tok();
    else tok = decl == 1 ? Tok::Constant : Tok::Text;
    lx.emit(a, b, tok);
    return;
  }
  if (binding) {
    bool fn = ts && nc == ':' && function_type(m);
    if (nc == '?' && lx.at(m + 1) == ':' && function_type(m + 1)) fn = true;
    if (f == JfParamPat && nc == ':') {
      lx.emit(a, b, var_tok());
      return;
    }
    lx.emit(a, b, fn ? Tok::Entity : var_tok());
    colon_type = ts;
    return;
  }
  if (was_member && f == JfClass) {
    if (w == Str("constructor") && nc == '(') {
      lx.emit(a, b, Tok::Keyword);
      params_next = true;
      return;
    }
    if (call || nc == '<') {
      lx.emit(a, b, Tok::Entity);
      params_next = true;
      return;
    }
    lx.emit(a, b, var_tok());
    colon_type = ts;
    return;
  }
  if (was_member && f == JfTypeLit) {
    bool fn = call || nc == '<' || (nc == ':' && function_type(m)) || (nc == '?' && lx.at(m + 1) == ':' && function_type(m + 1));
    lx.emit(a, b, fn ? Tok::Entity : var_tok());
    if (call) params_next = true;
    colon_type = true;
    return;
  }
  if (was_member && f == JfEnum) {
    lx.emit(a, b, Tok::Constant);
    return;
  }
  if (was_member && f == JfObject) {
    if (call) {
      lx.emit(a, b, Tok::Entity);
      params_next = true;
    } else if (nc == ':' && function_value(m)) {
      lx.emit(a, b, Tok::Entity);  // a key whose value is a function
    }
    return;  // keys and shorthand properties: plain
  }
  if (lx.starts(m, "=>") ) {
    lx.emit(a, b, var_tok());  // a lone arrow parameter
    return;
  }
  if (was_stmt && nc == ':' && lx.at(m + 1) != ':' && (f == JfTop || f == JfBlock)) {
    lx.emit(a, b, Tok::Entity);  // a label
    case_colon = true;
    return;
  }
  if (call) tok = Tok::Entity;
  else if (all_caps(w) || js_support_constant(w)) tok = Tok::Constant;
  else if (w == Str("module") && nc == '.') tok = Tok::Constant;
  if (a > 0 && lx.at(a - 1) == '@') {
    // A decorator; without arguments, the class member it decorates follows.
    tok = Tok::Entity;
    if (f == JfClass && nc != '(' && nc != '.') {
      member = true;
      decorated = false;
    }
  }
  lx.emit(a, b, tok);
}

void JsLex::code() {
  char ch = lx.c();
  u32 a = lx.i;
  bool control = control_next;
  if (!(ch == '/' && (lx.peek() == '/' || lx.peek() == '*'))) control_next = false;
  if (is_word_start(ch) || ch == '$' || (ch == '#' && (is_word_start(lx.peek()) || lx.peek() == '$'))) {
    word();
    return;
  }
  if (is_digit(ch) || (ch == '.' && is_digit(lx.peek()))) {
    number();
    if (in_type) type_fresh = false;
    return;
  }
  Tok pt = punct_tok();
  bool tp = type_params;
  type_params = false;
  bool ct = colon_type, ar = arrow_ret;
  colon_type = arrow_ret = false;
  switch (ch) {
    case '"':
    case '\'':
      string(ch);
      member = false;
      colon_type = false;
      if (in_type) type_fresh = false;
      return;
    case '`':
      lx.emit(a, a + 1, Tok::String);
      lx.i++;
      push(JfTemplate);
      return;
    case '/':
      if (lx.peek() == '/') {
        lx.emit(a, lx.n, Tok::Comment);
        lx.i = lx.n;
        return;
      }
      if (lx.peek() == '*') {
        comment = lx.at(a + 2) == '*' && lx.at(a + 3) != '/' ? 2 : 1;
        lx.i += 2;
        lx.emit(a, lx.i, Tok::Comment);
        block_comment();
        return;
      }
      if (expr_ok && js_regex_closes(lx, a)) {
        regex();
        return;
      }
      break;
    case '{': {
      lx.i++;
      lx.emit(a, lx.i, pt);
      u8 kind;
      if (in_type && type_fresh) kind = JfTypeLit;
      else if (brace_next) kind = brace_next;
      else if (in_type) kind = JfBlock;
      else if ((top() == JfParams || top() == JfParamPat) && member) kind = JfParamPat;
      else if (decl_name) kind = JfPattern;
      else if (top() == JfPattern && member) kind = JfPattern;
      else if (stmt) kind = JfBlock;
      else {
        u32 p = a;
        while (p > 0 && is_space(lx.s[p - 1])) p--;
        char pc = p ? lx.s[p - 1] : 0;
        bool after_arrow = p >= 2 && lx.s[p - 1] == '>' && lx.s[p - 2] == '=';
        auto word_before = [&](Str w) {
          return p >= w.len() && lx.starts(p - (u32)w.len(), w) && (p == w.len() || !is_word(lx.s[p - w.len() - 1]));
        };
        if (pc == ')' || after_arrow) kind = JfBlock;
        else if (p == 0 && !expr_ok) kind = JfBlock;
        else if (word_before("else") || word_before("try") || word_before("finally") || word_before("do")) kind = JfBlock;
        else kind = JfObject;
      }
      bool was_decl = decl_name;
      if (in_type && !type_fresh) leave_type();
      brace_next = 0;
      heritage = false;
      push(kind);
      decl_name = false;
      (void)was_decl;
      expr_ok = true;
      return;
    }
    case '}': {
      lx.i++;
      close_ternaries();
      u8 f = top();
      if (f == JfTmplExpr) {
        lx.emit(a, lx.i, Tok::String);
        pop();
        return;
      }
      if (f == JfJsxExpr) {
        lx.emit(a, lx.i, pt);
        pop();
        return;
      }
      if (in_type && depth() == type_depth) leave_type();
      u8 popped = pop();
      lx.emit(a, lx.i, punct_tok());
      expr_ok = popped == JfBlock;
      if (popped == JfPattern || popped == JfParamPat) colon_type = ts;
      if (popped == JfPattern && decl && top() != JfPattern) decl_name = false;
      return;
    }
    case '(': {
      lx.i++;
      lx.emit(a, lx.i, pt);
      u8 kind = control ? JfControl : JfParen;
      bool arrow = !in_type && !params_next && arrow_params(a);
      if (params_next || in_type || arrow) kind = JfParams;
      if (in_type) type_fresh = false;
      params_next = false;
      entity_next = false;
      u32 d = depth();
      push(kind);
      if (d < 32) arrow_frame[d] = arrow;
      expr_ok = true;
      return;
    }
    case ')': {
      lx.i++;
      close_ternaries();
      if (in_type && depth() == type_depth) leave_type();
      u32 d = depth();
      bool arrow = d > 0 && d - 1 < 32 && arrow_frame[d - 1];
      if (d > 0 && d - 1 < 32) arrow_frame[d - 1] = 0;
      u8 popped = pop();
      lx.emit(a, lx.i, punct_tok());
      expr_ok = popped == JfControl;
      if (popped == JfParams && ts) {
        colon_type = true;
        arrow_ret = arrow;
      }
      // A decorator's arguments end: the class member it decorates follows.
      if (decorated && top() == JfClass) {
        decorated = false;
        member = true;
      }
      return;
    }
    case '[': {
      lx.i++;
      lx.emit(a, lx.i, pt);
      u8 kind = JfBracket;
      if ((top() == JfParams || top() == JfParamPat) && member) kind = JfParamPat;
      else if (decl_name) kind = JfPattern;
      bool was_type = in_type;
      if (in_type) type_fresh = false;
      push(kind);
      decl_name = false;
      if (was_type) {
        // A tuple type (or an array type's []): types separated by commas.
        enter_type();
        type_list = true;
      }
      expr_ok = true;
      return;
    }
    case ']': {
      lx.i++;
      close_ternaries();
      u8 popped = pop();
      lx.emit(a, lx.i, punct_tok());
      if (popped == JfPattern || popped == JfParamPat) colon_type = ts;
      // A computed member name: [Symbol.iterator]() { } is a method.
      u8 t = top();
      if (popped == JfBracket && (t == JfClass || t == JfObject || t == JfTypeLit) && lx.at(lx.next_nonspace(lx.i)) == '(')
        params_next = true;
      expr_ok = false;
      return;
    }
    case ';':
      lx.i++;
      lx.emit(a, lx.i, pt);
      close_ternaries();
      leave_type();
      decl = 0;
      decl_name = false;
      expr_ok = true;
      import_stmt = false;
      {
        u8 f = top();
        stmt = f == JfTop || f == JfBlock;
        member = f == JfClass || f == JfTypeLit;
      }
      heritage = false;
      return;
    case ',': {
      lx.i++;
      lx.emit(a, lx.i, pt);
      if (in_type && depth() == type_depth) {
        if (type_list) type_fresh = true;  // the next type of a list
        else leave_type();
      }
      u8 f = top();
      member = !in_type && (f == JfObject || f == JfParams || f == JfPattern || f == JfParamPat || f == JfEnum || f == JfTypeLit);
      if (decl && depth() == decl_depth && !in_type) decl_name = true;
      expr_ok = true;
      return;
    }
    case '@':
      lx.i++;
      lx.emit(a, lx.i, pt);
      decorated = top() == JfClass;
      return;
    case '<':
      if (in_type) {
        open_angle(a, pt, JfTypeArgs);
        return;
      }
      if ((tp || (ts && expr_ok && is_word_start(lx.peek()) && js_generic_params(lx, lx.i, jsx))) && ts) {
        // Type parameters: function f<T>, class A<T extends B>, type X<T> =, a generic arrow <T,>(.
        open_angle(a, pt, JfGenerics);
        return;
      }
      if (jsx && expr_ok && (is_word_start(lx.peek()) || lx.peek() == '>' || lx.peek() == '$')) {
        jsx_open();
        return;
      }
      if (ts && !expr_ok && lx.i > 0 && (is_word(lx.s[lx.i - 1]) || lx.s[lx.i - 1] == '$') && generic_call(lx.i)) {
        // Generic arguments of a call: f<T>(...).
        open_angle(a, pt, JfGenerics);
        return;
      }
      break;
    case '>':
      if (top() == JfTypeArgs || top() == JfGenerics) {
        lx.i++;
        lx.emit(a, lx.i, pt);
        pop();
        return;
      }
      break;
    case ':':
      lx.i++;
      if (lx.c() == ':') break;
      if (top() == JfTernary) {
        // The else branch of a conditional (types too: the in_type of the conditional comes back).
        pop();
        lx.emit(a, lx.i, Tok::Keyword);
        if (in_type) type_fresh = true;
        expr_ok = true;
        return;
      }
      if (case_colon) {
        case_colon = false;
        lx.emit(a, lx.i, pt);
        stmt = true;
        expr_ok = true;
        return;
      }
      if (ct) {
        lx.emit(a, lx.i, Tok::Keyword);
        enter_type();
        arrow_type = ar;
        expr_ok = true;
        return;
      }
      lx.emit(a, lx.i, pt);
      expr_ok = true;
      if (in_type) type_fresh = true;
      // { key: binding } in a destructuring: the binding follows.
      if (top() == JfPattern || top() == JfParamPat) member = true;
      return;
    case '?': {
      if (lx.peek() == '.' && !is_digit(lx.at(lx.i + 2))) {
        lx.i += 2;
        lx.emit(a, lx.i, pt);
        return;
      }
      if (lx.peek() == '?') break;
      lx.i++;
      lx.emit(a, lx.i, Tok::Keyword);
      if (lx.c() == ':' || lx.c() == ')' || lx.c() == ',' || lx.c() == '=') {
        // An optional parameter or member: x?: T.
        if (lx.c() == ':') colon_type = ts;
        return;
      }
      // A conditional: its then branch is a frame the : ends (it may span lines).
      bool was_type = in_type;
      push(JfTernary);
      if (was_type) enter_type();
      expr_ok = true;
      return;
    }
    case '.':
      if (lx.starts("...")) {
        lx.i += 3;
        lx.emit(a, lx.i, Tok::Keyword);
        expr_ok = true;
        if (top() == JfParams || top() == JfParamPat) member = true;
        if (top() == JfPattern) member = true;
        return;
      }
      lx.i++;
      lx.emit(a, lx.i, pt);
      return;
    case '=':
      if (lx.peek() == '>') {
        // The arrow ends an arrow function's return type; in a function type it continues the type.
        if (in_type && arrow_type && depth() == type_depth) leave_type();
        lx.i += 2;
        lx.emit(a, lx.i, Tok::Keyword);
        expr_ok = true;
        if (in_type) type_fresh = true;
        return;
      }
      if (type_alias && lx.peek() != '=') {
        type_alias = false;
        lx.i++;
        lx.emit(a, lx.i, Tok::Keyword);
        enter_type();
        alias_type = true;
        expr_ok = true;
        return;
      }
      // An initializer or default value ends a type; in a type list it is a default type (<T = U>).
      if (lx.peek() != '=' && in_type && depth() == type_depth && !type_list) leave_type();
      if (lx.peek() != '=') decl_name = false;
      break;
    default: break;
  }
  // Operators: the longest of = == === != !== < <= << <<= > >= >> >>= >>> >>>= + ++ += - -- -=
  // * ** *= **= / /= % %= & && &= &&= | || |= ||= ^ ^= ! ~ and the nullish ones.
  static const char* const ops[] = {">>>=", "===", "!==", "**=", "<<=", ">>=", ">>>", "&&=", "||=", "?\?=", "==",
                                    "!=",   "<=",  ">=",  "<<",  ">>",  "++",  "--",  "+=",  "-=",  "*=",  "/=",
                                    "%=",   "&=",  "|=",  "^=",  "**",  "&&",  "||",  "??"};
  if (strchr("=!<>+-*/%&|^~?", ch)) {
    u32 len = 1;
    for (const char* op : ops) {
      u32 n = (u32)strlen(op);
      if (lx.starts(Str(op, n))) {
        len = n;
        break;
      }
    }
    lx.i += len;
    // import * as x, export * from: the namespace star.
    bool star = len == 1 && ch == '*' && import_stmt;
    lx.emit(a, lx.i, star ? Tok::Constant : Tok::Keyword);
    bool postfix = (len == 2 && (lx.s[a] == '+' || lx.s[a] == '-') && lx.s[a + 1] == lx.s[a]);
    expr_ok = !postfix;
    if (in_type && (ch == '|' || ch == '&')) type_fresh = true;
    return;
  }
  lx.i++;
  lx.emit(a, lx.i, pt);
}

void JsLex::line() {
  while (lx.i < lx.n) {
    if (comment) {
      block_comment();
      continue;
    }
    u8 f = top();
    if (f == JfSingle || f == JfDouble) { string(f == JfDouble ? '"' : '\'', true); continue; }
    if (f == JfAttrSingle || f == JfAttrDouble) {
      char q = f == JfAttrDouble ? '"' : '\'';
      u32 a = lx.i;
      while (!lx.eol() && lx.c() != q) lx.i++;
      if (!lx.eol()) { lx.i++; pop(); }
      lx.emit_to_here(a, Tok::String);
      continue;
    }
    if (f == JfTemplate) {
      template_text();
      continue;
    }
    if (f == JfJsxTag) {
      jsx_tag();
      continue;
    }
    if (f == JfJsxBody) {
      jsx_body();
      continue;
    }
    if (is_space(lx.c())) {
      lx.i++;
      continue;
    }
    if ((u8)lx.c() >= 128) {
      u32 n = js_space(lx,lx.i);
      if (n) { lx.i += n; continue; }
    }
    code();
  }
}

St lex_js_segment(Lx& lx, St st, bool ts, bool jsx, u32 cap) {
  JsLex js(lx, ts, jsx);
  js.comment = (u32)(st & 3);
  js.expr_ok = !(st & 4);
  js.control_next = (st & 32) != 0;
  js.fs.load(st, kJsFrameShift, cap, 5, lx.state->spill);
  u8 f = js.top();
  js.member = f == JfObject || f == JfClass || f == JfTypeLit || f == JfEnum || f == JfParams || f == JfPattern ||
              f == JfParamPat;
  js.stmt = (f == JfTop || f == JfBlock) && js.expr_ok;
  // A type alias goes on after `type X =`, and on lines that start with | or &.
  char first = lx.at(lx.next_nonspace(0));
  if ((st & 16) || ((st & 8) && (first == '|' || first == '&'))) {
    js.enter_type();
    js.alias_type = true;
    js.stmt = false;
  }
  js.line();
  if (js.fs.over || lx.state->spill) save_bytes(*lx.state, js.fs.tail(), js.fs.over);
  bool alias = js.alias_type && js.in_type && js.depth() == js.type_depth;
  St out = (St)js.comment | (js.expr_ok ? 0 : 4) | (alias ? 8 : 0) | (alias && js.type_fresh ? 16 : 0);
  return out | ((St)js.control_next << 5) | js.fs.save(kJsFrameShift);
}

St lex_js(Lx& x, St st, bool ts, bool jsx, u32 cap) {
  u32 at = 0, scan = 0;
  while (scan < x.n) {
    auto* p = (const char*)memchr(x.s + scan, 0xe2, x.n-scan);
    if (!p) break;
    u32 i = (u32)(p-x.s);
    if ((u8)x.at(i+1) == 0x80 && ((u8)x.at(i+2) == 0xa8 || (u8)x.at(i+2) == 0xa9)) {
      Lx part{x.s+at,i-at,0,x.base+at,x.out,x.state};
      st = lex_js_segment(part,st,ts,jsx,cap);
      at = i+3;
    }
    scan = max(at,i+1);
  }
  if (!at) return lex_js_segment(x,st,ts,jsx,cap);
  Lx part{x.s+at,x.n-at,0,x.base+at,x.out,x.state};
  x.i = x.n;
  return lex_js_segment(part,st,ts,jsx,cap);
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Driver

namespace {

// One line of a language from a state (the embedding languages call this for their guests).
#include "syntax_languages.inc"
#include "syntax_markup.inc"

St lex_line(Lang lang, Lx& lx, St st) {
  switch (lang) {
    case Lang::C: return lex_source<Lang::C>(lx, st);
    case Lang::Cpp: return lex_source<Lang::Cpp>(lx, st);
    case Lang::Rust: return lex_source<Lang::Rust>(lx, st);
    case Lang::Python: return lex_source<Lang::Python>(lx, st);
    case Lang::Go: return lex_source<Lang::Go>(lx, st);
    case Lang::Shell: return lex_source<Lang::Shell>(lx, st);
    case Lang::Css: return lex_css(lx, st);
    case Lang::Html:
    case Lang::Xml: return lex_markup(lx, st, lang == Lang::Html);
    case Lang::Markdown: return lex_markdown(lx, st);
    case Lang::TypeScript: return lex_js(lx, st, true, false, kJsFrames);
    case Lang::Tsx: return lex_js(lx, st, true, true, kJsFrames);
    case Lang::JavaScript:
    case Lang::Jsx: return lex_js(lx, st, false, true, kJsFrames);
    case Lang::Json: return lex_json(lx, st);
    case Lang::Diff: return lex_diff(lx, st);
    default: return 0;
  }
}

}  // namespace

LineState highlight_line(Lang lang, LineState state, Str line, u32 base, Array<Span>* out) {
#if IW_DEBUG
  if (find(line,'\n')>=0) {
    log_info("syntax::highlight_line: input at byte %u contains a line feed; pass one line without LF, or use highlight for a whole file (line skipped)",base);
    return state;
  }
#endif
  Lx lx;
  lx.s = line.ptr;
  lx.n = (u32)line.len();
  if (lx.n && line[lx.n-1] == '\r') lx.n--;
  lx.base = base;
  lx.out = out;
  lx.state = &state;
  St result = lex_line(lang, lx, st_of(state));
  state.lo = (u64)result;
  state.hi = (u64)(result >> 64);
  return state;
}

LineState highlight(Lang lang, Str text, Array<Span>* out) {
  LineState st;
  if (!text.len()) return st;
  usize start = 0;
  for (;;) {
    isize nl = find(text, '\n', start);
    usize end = nl < 0 ? text.len() : (usize)nl;
    st = highlight_line(lang, move(st), Str(text.ptr + start, end - start), (u32)start, out);
    if (nl < 0) break;
    start = end + 1;
  }
  return st;
}

void code_runs(Str line, Slice<const Span> spans, u32 base, bool light_surface, Array<text::ColorRun>* out) {
  const Theme& left = kCodeThemes[0];
  const Theme& right = kCodeThemes[light_surface ? 0 : 1];
  auto ink = [&](u32 a, u32 b, Tok tok) {
    const u32 index = (u32)tok;
    const u8 font = left.font[index];
    // Bold shapes in the mono bold face, at the same advance. Italic (comments) stays the
    // paint-only slant, so most rows keep color-only runs.
    out->push({.from = base + a,
               .to = base + b,
               .light = left.color[index],
               .dark = right.color[index],
               .oblique = font & FontItalic ? 1u : 0u,
               .underline = font & FontUnderline ? 1u : 0u,
               .strike = font & FontStrike ? 1u : 0u,
               .weight = font & FontBold ? text::kRunBolder : 0u});
  };
  auto in = [&](u32 at, const char* set) { return line[at] && strchr(set, line[at]); };
  constexpr const char* kGap = "{}()[]:;,.=+-*/<>!?&|%";
  auto gap = [&](u32 a, u32 b) {
    while (a < b) {
      if (in(a, kGap)) {
        const u32 start = a++;
        while (a < b && in(a, kGap)) a++;
        ink(start, a, Tok::Punctuation);
      } else {
        a++;
      }
    }
  };
  u32 at = 0;
  for (const Span& s : spans) {
    gap(at, s.from);
    ink(s.from, s.to, s.tok == Tok::Keyword && in(s.from, "=+-*/<>!?&|%^~:") ? Tok::Punctuation : s.tok);
    at = s.to;
  }
  gap(at, (u32)line.len());
}

// ---------------------------------------------------------------------------------------------
// Incremental line states

void line_states_reset(LineStates* ls, Lang lang, u32 line_count) {
  ls->lang = lang;
  ls->starts.clear();
  ls->starts.resize(max<u32>(line_count, 1));
  ls->starts[0] = LineState{};
  ls->clean = 1;
  ls->known = 1;
  ls->dirty.clear();
}

void line_states_edit(LineStates* ls, u32 line, u32 removed, u32 inserted) {
  u32 count = ls->starts.len;
#if IW_DEBUG
  if (line>=count || removed>=count-line) {
    log_info("syntax::line_states_edit: line %u, removed %u, cached lines %u; call line_states_reset first and use zero-based line indices and removed line-feed counts (edit ignored)",
             line,removed,count);
    return;
  }
#endif
  if (!count) return;
  line = min(line, count - 1);
  removed = min(removed, count - 1 - line);
  // starts[line] stays (the lines above did not change); the start states of the removed lines go,
  // the inserted lines get unknown ones.
  if (removed) ls->starts.remove_range(line + 1, line + 1 + removed);
  if (inserted) {
    u32 tail = ls->starts.len - line - 1;
    u32 old = ls->starts.len;
    ls->starts.resize(old + inserted);
    LineState* gap = ls->starts.data + line + 1;
    for (u32 k = tail; k; k--) gap[inserted+k-1] = move(gap[k-1]);
    for (u32 k = 0; k < inserted; k++) gap[k] = LineState{};
  }
  ls->known = ls->known > line + removed ? ls->known - removed + inserted : min(ls->known, line + 1);
  auto moved = [&](u32 i) { return i <= line ? i : i <= line+removed ? line : i-removed+inserted; };
  for (auto& r : ls->dirty) { r.first = moved(r.first); r.stop = moved(r.stop); }
  u32 first = line, stop = line + inserted + 1, k = 0;
  while (k < ls->dirty.len && ls->dirty[k].stop < first) k++;
  u32 j = k;
  while (j < ls->dirty.len && ls->dirty[j].first <= stop) {
    first = min(first, ls->dirty[j].first);
    stop = max(stop, ls->dirty[j++].stop);
  }
  ls->dirty.remove_range(k,j);
  ls->dirty.insert(k, {first, stop});
  ls->clean = min(ls->known, ls->dirty[0].first+1);
}

u32 line_states_update(LineStates* ls, u32 until, const Fn<Str(u32)>& line, Array<Span>* scratch,
                       const Fn<void(u32, Slice<const Span>)>& sink) {
#if IW_DEBUG
  if (sink && !scratch)
    log_info("syntax::line_states_update: a sink needs a scratch for the spans; pass an Array<Span> the caller "
             "keeps (sink skipped)");
#endif
  const bool spans = sink && scratch;
  u32 count = ls->starts.len;
  if (!count || !ls->clean) return 0;
  until = min(until, count);
  u32 done = 0;
  while (ls->clean < until) {
    u32 j = ls->clean - 1;  // tokenize line j: its end is the start of line j + 1
    if (spans) scratch->clear();
    LineState end = highlight_line(ls->lang, ls->starts[j], line(j), 0, spans ? scratch : nullptr);
    done++;
    if (ls->dirty.len && ls->dirty[0].first <= j) {
      auto& r = ls->dirty[0];
      bool same = j+1 < ls->known && end == ls->starts[j+1];
      if (j+1 >= r.stop && (same || j+1 >= ls->known)) ls->dirty.remove(0);
      else {
        r.first = j+1;
        r.stop = max(r.first,r.stop);
        if (ls->dirty.len > 1 && r.first >= ls->dirty[1].first) {
          r.stop = max(r.stop,ls->dirty[1].stop);
          ls->dirty.remove(1);
        }
      }
    }
    ls->starts[j + 1] = move(end);
    ls->known = max(ls->known, j+2);
    ls->clean = ls->dirty.len ? min(ls->known, ls->dirty[0].first+1) : ls->known;
    if (spans) sink(j, scratch->slice());
  }
  ls->tokenized += done;
  return done;
}

// ---------------------------------------------------------------------------------------------
// Terminal output

namespace {

// xterm's 256 color palette past the first 16: a 6x6x6 cube, then 24 grays.
Color xterm_color(u32 k) {
  if (k >= 232) {
    u8 v = (u8)(8 + 10 * (k - 232));
    return Color{v, v, v, 255};
  }
  k -= 16;
  auto level = [](u32 x) { return (u8)(x ? 55 + 40 * x : 0); };
  return Color{level(k / 36), level(k / 6 % 6), level(k % 6), 255};
}

struct AnsiPen {
  i32 fg = -1;       // 0-15: theme colors, 16-255: palette, -1: default
  Color fg_rgb;      // fg == 256: a 24-bit color
  u8 font = 0;
  bool dim = false;
};

}  // namespace

void ansi_parse(Str text, String* out_text, Array<AnsiSpan>* out) {
  AnsiPen pen;
  usize base = out_text->len();
  u32 run = (u32)base;  // where the current pen's text starts
  auto flush = [&](u32 end) {
    if (end > run && (pen.fg >= 0 || pen.font || pen.dim)) {
      AnsiSpan sp;
      sp.from = run;
      sp.to = end;
      sp.font = pen.font;
      if (pen.fg >= 0) {
        sp.light = pen.fg < 16 ? kCodeThemes[0].ansi[pen.fg] : pen.fg < 256 ? xterm_color((u32)pen.fg) : pen.fg_rgb;
        sp.dark = pen.fg < 16 ? kCodeThemes[1].ansi[pen.fg] : pen.fg < 256 ? xterm_color((u32)pen.fg) : pen.fg_rgb;
      }
      if (pen.dim) {
        // Dim: the color (or the foreground) at half opacity.
        if (!sp.light.a) sp.light = kCodeThemes[0].foreground;
        if (!sp.dark.a) sp.dark = kCodeThemes[1].foreground;
        sp.light.a = sp.dark.a = 128;
      }
      out->push(sp);
    }
    run = end;
  };
  for (usize i = 0; i < text.len();) {
    char c = text[i];
    if (c == '\n') {
      // Colors do not carry across lines.
      out_text->append('\n');
      flush((u32)out_text->len() - 1);
      pen = AnsiPen();
      run = (u32)out_text->len();
      i++;
      continue;
    }
    if (c != 0x1b) {
      usize j = i;
      while (j < text.len() && text[j] != 0x1b && text[j] != '\n') j++;
      out_text->append(Str(text.ptr + i, j - i));
      i = j;
      continue;
    }
    // ESC [ params final: CSI. Only SGR (final m) changes the pen; the rest is dropped.
    if (i + 1 >= text.len() || text[i + 1] != '[') {
      i += i + 1 < text.len() ? 2 : 1;
      continue;
    }
    usize j = i + 2;
    while (j < text.len() && ((text[j] >= '0' && text[j] <= '9') || text[j] == ';' || text[j] == ':')) j++;
    if (j >= text.len()) break;
    char final = text[j];
    if (final == 'm') {
      flush((u32)out_text->len());
      u32 params[32];
      u32 count = 0, v = 0;
      bool any = false;
      for (usize k = i + 2; k < j; k++) {
        if (text[k] == ';' || text[k] == ':') {
          if (count < 32) params[count++] = v;
          v = 0;
          any = false;
        } else {
          v = v * 10 + (u32)(text[k] - '0');
          any = true;
        }
      }
      if ((any || count == 0 || text[j - 1] == ';') && count < 32) params[count++] = v;
      for (u32 k = 0; k < count; k++) {
        u32 p = params[k];
        if (p == 0) pen = AnsiPen();
        else if (p == 1) pen.font |= FontBold;
        else if (p == 2) pen.dim = true;
        else if (p == 3) pen.font |= FontItalic;
        else if (p == 4) pen.font |= FontUnderline;
        else if (p == 9) pen.font |= FontStrike;
        else if (p == 22) {
          pen.font &= (u8)~FontBold;
          pen.dim = false;
        } else if (p == 23) pen.font &= (u8)~FontItalic;
        else if (p == 24) pen.font &= (u8)~FontUnderline;
        else if (p == 29) pen.font &= (u8)~FontStrike;
        else if (p >= 30 && p <= 37) pen.fg = (i32)(p - 30);
        else if (p >= 90 && p <= 97) pen.fg = (i32)(p - 90 + 8);
        else if (p == 39) pen.fg = -1;
        else if (p == 38 && k + 2 < count && params[k + 1] == 5) {
          pen.fg = (i32)min<u32>(params[k + 2], 255);
          k += 2;
        } else if (p == 38 && k + 4 < count && params[k + 1] == 2) {
          pen.fg = 256;
          pen.fg_rgb = Color{(u8)params[k + 2], (u8)params[k + 3], (u8)params[k + 4], 255};
          k += 4;
        } else if ((p == 48) && k + 1 < count) {
          k += params[k + 1] == 5 ? 2 : params[k + 1] == 2 ? 4 : 1;  // backgrounds: not drawn
        }
      }
    }
    i = j + 1;
  }
  flush((u32)out_text->len());
}

}  // namespace iw::syntax
