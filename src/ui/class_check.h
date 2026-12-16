#pragma once
// Class strings checked at compile time (#204). A string literal passed where classes go
// (div("flex items-center", ...), el->classes = "...", constexpr Classes k = "...") binds to the
// consteval constructor of Classes: every class of it must name a known utility (a static utility
// like `items-center`, or a functional root like `p` in `p-4`) and known variants (`hover:`,
// `data-[state=open]:`, `md:`...), else the build fails; the string's hash is computed there too,
// so the class cache finds the compiled set without hashing (ui/classes.cpp). A Str (a string
// built or chosen at run time) converts too and takes the run-time path, as before.
//
// A typo is a compile error whose notes name the class and the closest known name:
//
//   div("flex itmes-center", ...);
//   error: call to consteval function 'iw::ui::Classes::Classes<18ULL>' is not a constant expression
//   note: non-constexpr function 'unknown_class_in_literal' cannot be used in a constant expression
//   note: in call to 'unknown_class({&"flex itmes-center"[5], 12}, &"items-center"[0])'
//
// that is: the class at offset 5 of the literal, 12 characters long ("itmes-center"), did you mean
// "items-center"? unknown_variant(...) names a variant the same way (`hovr` in "hovr:bg-muted").
//
// The check knows names, not values: `bg-reed-500` passes (the root `bg` exists) and is reported
// at run time in debug builds like any unknown class. It accepts everything the run-time compiler
// accepts (tests/test_ui_style.cpp checks the tables against it), so it never rejects a valid class.
#include "base/hash.h"

namespace iw::ui {

// Functional utility roots: a value follows them (p-4, bg-muted, w-[13px]). ui/classes.cpp maps
// each to its handler.
#define IW_CLASS_ROOTS(X)                                                                                    \
  X(Inset, "inset") X(InsetX, "inset-x") X(InsetY, "inset-y") X(InsetS, "inset-s") X(InsetE, "inset-e")       \
  X(Start, "start") X(End, "end") X(Top, "top") X(Right, "right") X(Bottom, "bottom") X(Left, "left")         \
  X(Z, "z") X(OrderR, "order") X(Col, "col") X(ColSpan, "col-span") X(ColStart, "col-start")                 \
  X(ColEnd, "col-end") X(Row, "row") X(RowSpan, "row-span") X(RowStart, "row-start") X(RowEnd, "row-end")      \
  X(GridCols, "grid-cols") X(GridRows, "grid-rows") X(AutoCols, "auto-cols") X(AutoRows, "auto-rows")        \
  X(Gap, "gap") X(GapX, "gap-x") X(GapY, "gap-y") X(P, "p") X(Px, "px") X(Py, "py") X(Ps, "ps") X(Pe, "pe")  \
  X(Pt, "pt") X(Pr, "pr") X(Pb, "pb") X(Pl, "pl") X(M, "m") X(Mx, "mx") X(My, "my") X(Ms, "ms") X(Me, "me")  \
  X(Mt, "mt") X(Mr, "mr") X(Mb, "mb") X(Ml, "ml") X(SpaceX, "space-x") X(SpaceY, "space-y")                  \
  X(SpaceXReverse, "space-x-reverse") X(SpaceYReverse, "space-y-reverse") X(W, "w") X(H, "h")                \
  X(Size, "size") X(MinW, "min-w") X(MinH, "min-h") X(MaxW, "max-w") X(MaxH, "max-h") X(Aspect, "aspect")    \
  X(FlexR, "flex") X(Basis, "basis") X(Grow, "grow") X(Shrink, "shrink") X(FlexGrow, "flex-grow")            \
  X(FlexShrink, "flex-shrink") X(LineClamp, "line-clamp") X(Font, "font") X(Text, "text")                    \
  X(Tracking, "tracking") X(Leading, "leading") X(Decoration, "decoration")                                  \
  X(UnderlineOffset, "underline-offset") X(Bg, "bg") X(BgSize, "bg-size") X(BgPosition, "bg-position")        \
  X(Fill, "fill") X(Stroke, "stroke") X(Accent, "accent")                                                     \
  X(Caret, "caret") X(Placeholder, "placeholder") X(Border, "border") X(BorderX, "border-x")                  \
  X(BorderY, "border-y") X(BorderS, "border-s") X(BorderE, "border-e") X(BorderT, "border-t")                \
  X(BorderR, "border-r") X(BorderB, "border-b") X(BorderL, "border-l") X(DivideX, "divide-x")                \
  X(DivideY, "divide-y") X(Divide, "divide") X(DivideXReverse, "divide-x-reverse")                           \
  X(DivideYReverse, "divide-y-reverse") X(Rounded, "rounded") X(RoundedS, "rounded-s")                       \
  X(RoundedE, "rounded-e") X(RoundedT, "rounded-t") X(RoundedR, "rounded-r") X(RoundedB, "rounded-b")        \
  X(RoundedL, "rounded-l") X(RoundedSs, "rounded-ss") X(RoundedSe, "rounded-se") X(RoundedEe, "rounded-ee")  \
  X(RoundedEs, "rounded-es") X(RoundedTl, "rounded-tl") X(RoundedTr, "rounded-tr")                           \
  X(RoundedBr, "rounded-br") X(RoundedBl, "rounded-bl") X(Outline, "outline")                                \
  X(OutlineOffset, "outline-offset") X(Ring, "ring") X(RingOffset, "ring-offset") X(InsetRing, "inset-ring") \
  X(Shadow, "shadow") X(InsetShadow, "inset-shadow") X(Opacity, "opacity") X(Blur, "blur")                    \
  X(BackdropBlur, "backdrop-blur") X(Transition, "transition") X(Duration, "duration") X(Delay, "delay")      \
  X(Ease, "ease") X(Animate, "animate") X(Translate, "translate") X(TranslateX, "translate-x")                \
  X(TranslateY, "translate-y") X(Scale, "scale") X(ScaleX, "scale-x") X(ScaleY, "scale-y")                   \
  X(Rotate, "rotate") X(Skew, "skew") X(SkewX, "skew-x") X(SkewY, "skew-y") X(Origin, "origin")             \
  X(Object, "object")                                                                                      \
  X(Cursor, "cursor") X(Content, "content") X(List, "list") X(BorderSpacing, "border-spacing")              \
  X(BorderSpacingX, "border-spacing-x") X(BorderSpacingY, "border-spacing-y") X(Container, "@container")    \
  X(FadeIn, "fade-in")                                                                                       \
  X(FadeOut, "fade-out") X(ZoomIn, "zoom-in") X(ZoomOut, "zoom-out") X(SpinIn, "spin-in")                    \
  X(SpinOut, "spin-out") X(SlideInFromTop, "slide-in-from-top") X(SlideInFromBottom, "slide-in-from-bottom") \
  X(SlideInFromLeft, "slide-in-from-left") X(SlideInFromRight, "slide-in-from-right")                        \
  X(SlideInFromStart, "slide-in-from-start") X(SlideInFromEnd, "slide-in-from-end")                          \
  X(SlideOutToTop, "slide-out-to-top") X(SlideOutToBottom, "slide-out-to-bottom")                            \
  X(SlideOutToLeft, "slide-out-to-left") X(SlideOutToRight, "slide-out-to-right")                            \
  X(SlideOutToStart, "slide-out-to-start") X(SlideOutToEnd, "slide-out-to-end")                              \
  X(AnimationDuration, "animation-duration") X(Repeat, "repeat") X(Direction, "direction")                   \
  X(FillMode, "fill-mode") X(ScrollbarThumb, "scrollbar-thumb") X(ScrollbarTrack, "scrollbar-track")         \
  X(ScrollbarCorner, "scrollbar-corner") X(ScrollbarW, "scrollbar-w") X(ScrollbarH, "scrollbar-h")           \
  X(ScrollbarSize, "scrollbar-size") X(ScrollbarThumbRounded, "scrollbar-thumb-rounded")                     \
  X(ScrollbarTrackRounded, "scrollbar-track-rounded") X(ScrollbarP, "scrollbar-p")                           \
  X(ScrollbarPx, "scrollbar-px") X(ScrollbarPy, "scrollbar-py") X(ScrollbarPt, "scrollbar-pt")               \
  X(ScrollbarPr, "scrollbar-pr") X(ScrollbarPb, "scrollbar-pb") X(ScrollbarPl, "scrollbar-pl")               \
  X(ScrollbarM, "scrollbar-m") X(ScrollbarMx, "scrollbar-mx") X(ScrollbarMy, "scrollbar-my")                 \
  X(ScrollbarMt, "scrollbar-mt") X(ScrollbarMr, "scrollbar-mr") X(ScrollbarMb, "scrollbar-mb")               \
  X(ScrollbarMl, "scrollbar-ml") X(ScrollbarThumbMin, "scrollbar-thumb-min")                                 \
  X(ScrollbarDuration, "scrollbar-duration") X(ScrollbarDelay, "scrollbar-delay") X(BgLinear, "bg-linear")   \
  X(BgRadial, "bg-radial") X(BgConic, "bg-conic") X(From, "from") X(Via, "via") X(To, "to")

namespace class_check {

// Roots accepted and ignored (their utilities have no effect on Style): scroll margins and
// paddings, snap, columns, background sizes and positions, masks, filters other than blur,
// shadows of text and drop shadows, list images, indent, tab size, perspective...
inline constexpr const char* kIgnoredRoots[] = {
    "scroll-m", "scroll-mx", "scroll-my", "scroll-ms", "scroll-me", "scroll-mt", "scroll-mr", "scroll-mb",
    "scroll-ml", "scroll-p", "scroll-px", "scroll-py", "scroll-ps", "scroll-pe", "scroll-pt", "scroll-pr",
    "scroll-pb", "scroll-pl", "snap", "columns", "indent", "tab", "list-image", "perspective",
    "perspective-origin",
    "mask", "brightness", "contrast", "grayscale", "hue-rotate", "invert", "saturate", "sepia", "drop-shadow",
    "backdrop-brightness", "backdrop-contrast", "backdrop-grayscale", "backdrop-hue-rotate", "backdrop-invert",
    "backdrop-opacity", "backdrop-saturate", "backdrop-sepia", "text-shadow", "will-change", "contain",
    "font-stretch", "font-features", "translate-z",
    "scale-z", "rotate-x", "rotate-y", "rotate-z", "zoom", "align",
    "shimmer-color",
    "shimmer-duration", "shimmer-spread", "shimmer-angle", "blur-in", "blur-out", "play-state", "inset-bs",
    "inset-be",
};

struct VariantOrder {
  const char* name;
  u16 order;
};
// Registration order of the compiler's variants (src/variants.ts), then the component's custom variants
// (the theme stylesheet, registered after the core ones; `dark` keeps its core position).
inline constexpr VariantOrder kVariantOrder[] = {
    {"*", 1}, {"**", 2}, {"not", 3}, {"group", 4}, {"peer", 5}, {"first-letter", 6}, {"first-line", 7},
    {"marker", 8}, {"selection", 9}, {"file", 10}, {"placeholder", 11}, {"backdrop", 12}, {"details-content", 13},
    {"before", 14}, {"after", 15}, {"first", 16}, {"last", 17}, {"only", 18}, {"odd", 19}, {"even", 20},
    {"first-of-type", 21}, {"last-of-type", 22}, {"only-of-type", 23}, {"visited", 24}, {"target", 25},
    {"open", 26}, {"default", 27}, {"checked", 28}, {"indeterminate", 29}, {"placeholder-shown", 30},
    {"autofill", 31}, {"optional", 32}, {"required", 33}, {"valid", 34}, {"invalid", 35}, {"user-valid", 36},
    {"user-invalid", 37}, {"in-range", 38}, {"out-of-range", 39}, {"read-only", 40}, {"empty", 41},
    {"focus-within", 42}, {"hover", 43}, {"focus", 44}, {"focus-visible", 45}, {"active", 46}, {"enabled", 47},
    {"disabled", 48}, {"inert", 49}, {"in", 50}, {"has", 51}, {"aria", 52}, {"data", 53}, {"nth", 54},
    {"nth-last", 55}, {"nth-of-type", 56}, {"nth-last-of-type", 57}, {"supports", 58}, {"motion-safe", 59},
    {"motion-reduce", 60}, {"contrast-more", 61}, {"contrast-less", 62}, {"max", 63}, {"sm", 64}, {"md", 64},
    {"lg", 64}, {"xl", 64}, {"2xl", 64}, {"min", 64}, {"@max", 65}, {"@", 66}, {"@min", 66}, {"portrait", 67},
    {"landscape", 68}, {"ltr", 69}, {"rtl", 70}, {"dark", 71}, {"starting", 72}, {"print", 73},
    {"forced-colors", 74}, {"inverted-colors", 75}, {"pointer-none", 76}, {"pointer-coarse", 77},
    {"pointer-fine", 78}, {"any-pointer-none", 79}, {"any-pointer-coarse", 80}, {"any-pointer-fine", 81},
    {"noscript", 82}, {"data-open", 83}, {"data-closed", 84}, {"data-checked", 85}, {"data-unchecked", 86},
    {"data-selected", 87}, {"data-disabled", 88}, {"data-active", 89}, {"data-horizontal", 90},
    {"data-vertical", 91}, {"scrollbar-hover", 92}, {"scrollbar-active", 93},
};

// Variants with a value ("name-value"), longest first: data-[state=open], group-hover, max-md...
inline constexpr const char* kFunctionalVariants[] = {
    "nth-last-of-type", "nth-of-type", "nth-last", "nth", "supports", "group", "peer", "aria", "data", "not", "has",
    "in", "max", "min", "@max", "@min"};

// Static utilities whose names a root and a value do not already cover (`flex` and `p-4` are covered
// by the roots `flex` and `p`; `items-center` is not). A test compares this list with the run-time
// table both ways (each entry is a static utility; each static utility passes the check).
inline constexpr const char* kStaticNames[] = {
#include "ui/class_static_names.inc"
};

struct Span {
  const char* p = nullptr;
  u32 n = 0;
};

constexpr u32 length(const char* s) {
  u32 n = 0;
  while (s[n]) n++;
  return n;
}
constexpr bool same(Span a, const char* b, u32 bn) {
  if (a.n != bn) return false;
  for (u32 i = 0; i < bn; i++)
    if (a.p[i] != b[i]) return false;
  return true;
}
constexpr bool same(Span a, const char* b) { return same(a, b, length(b)); }
constexpr bool starts(Span a, const char* b) {
  u32 n = length(b);
  return a.n >= n && same(Span{a.p, n}, b, n);
}
constexpr bool contains(Span a, char c) {
  for (u32 i = 0; i < a.n; i++)
    if (a.p[i] == c) return true;
  return false;
}
constexpr bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }

// The name table: open addressing over FNV-1a, built once per translation unit.
enum : u8 { kRoot = 1, kStatic = 2, kVariant = 4, kSpecial = 8 };
struct Slot {
  const char* s = nullptr;
  u32 len = 0;
  u32 kinds = 0;
};
constexpr u32 kSlotCount = 4096;
struct Table {
  Slot slots[kSlotCount];
  u32 count = 0;
};
constexpr u32 name_hash(Span s) {
  u32 h = 2166136261u;
  for (u32 i = 0; i < s.n; i++) h = (h ^ (u8)s.p[i]) * 16777619u;
  return h;
}
constexpr void table_add(Table& t, const char* s, u32 kind) {
  Span name{s, length(s)};
  for (u32 i = name_hash(name) & (kSlotCount - 1);; i = (i + 1) & (kSlotCount - 1)) {
    Slot& e = t.slots[i];
    if (!e.s) {
      e = {s, name.n, kind};
      t.count++;
      return;
    }
    if (same(name, e.s, e.len)) {
      e.kinds |= kind;
      return;
    }
  }
}
constexpr bool is_functional_variant(const char* name) {
  Span n{name, length(name)};
  for (const char* f : kFunctionalVariants)
    if (same(n, f)) return true;
  return same(n, "@");
}
constexpr Table build_table() {
  Table t;
  const char* roots[] = {
#define IW_CLASS_ROOT_NAME(id, name) name,
      IW_CLASS_ROOTS(IW_CLASS_ROOT_NAME)
#undef IW_CLASS_ROOT_NAME
  };
  for (const char* r : roots) table_add(t, r, kRoot);
  for (const char* r : kIgnoredRoots) table_add(t, r, kRoot);
  for (const char* s : kStaticNames) table_add(t, s, kStatic);
  table_add(t, "typeset", kSpecial);
  for (const VariantOrder& v : kVariantOrder)
    if (!is_functional_variant(v.name)) table_add(t, v.name, kVariant);
  return t;
}
inline constexpr Table kTable = build_table();
static_assert(kTable.count * 2 <= kSlotCount, "class name table too full: raise kSlotCount");

constexpr bool has(Span s, u32 kind) {
  for (u32 i = name_hash(s) & (kSlotCount - 1);; i = (i + 1) & (kSlotCount - 1)) {
    const Slot& e = kTable.slots[i];
    if (!e.s) return false;
    if (same(s, e.s, e.len)) return (e.kinds & kind) != 0;
  }
}

// ui/classes.cpp segment(): splits on sep outside brackets, parentheses and quotes. Returns the
// count; parts beyond max are not written.
constexpr u32 segment(Span s, char sep, Span* out, u32 max) {
  u32 n = 0, start = 0;
  i32 depth = 0;
  char quote = 0;
  for (u32 i = 0; i < s.n; i++) {
    char c = s.p[i];
    if (c == '\\' && i + 1 < s.n) {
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
      if (n < max) out[n] = {s.p + start, i - start};
      n++;
      start = i + 1;
    }
  }
  if (n < max) out[n] = {s.p + start, s.n - start};
  return n + 1;
}

// The functional part of a utility (ui/classes.cpp compile_utility without the value handlers):
// a root followed by nothing, "-value", "-[arbitrary]" or "-(var)", with an optional /modifier.
constexpr bool root_utility(Span base) {
  Span parts[3];
  u32 nparts = segment(base, '/', parts, 3);
  if (nparts > 2 || (nparts == 2 && parts[1].n == 0)) return false;
  Span w = parts[0];
  if (w.n && (w.p[w.n - 1] == ']' || w.p[w.n - 1] == ')')) {
    char open = w.p[w.n - 1] == ']' ? '[' : '(';
    for (u32 i = 0; i + 1 < w.n; i++)
      if (w.p[i] == '-' && w.p[i + 1] == open) return i > 0 && has({w.p, i}, kRoot);
    return false;
  }
  if (has(w, kRoot)) return true;
  for (u32 i = w.n; i-- > 1;) {
    if (w.p[i] != '-') continue;
    if (i + 1 == w.n) return false;
    if (has({w.p, i}, kRoot)) return true;
  }
  return false;
}

// The utility part of a class (after variants and `!`).
constexpr bool utility_known(Span base) {
  if (!base.n) return false;
  if (base.p[0] == '[') return true;  // arbitrary property: [mask-type:luminance]
  bool negative = base.p[0] == '-' && base.n > 1 && base.p[1] != '-';
  if (negative) base = {base.p + 1, base.n - 1};
  if (!negative && !contains(base, '[') && !contains(base, '(') && has(base, kStatic)) return true;
  return root_utility(base);
}

constexpr bool variant_known(Span v) {
  if (!v.n) return false;
  if (same(v, "*") || same(v, "**") || has(v, kVariant)) return true;
  if (v.n >= 2 && v.p[0] == '[' && v.p[v.n - 1] == ']') return true;  // [&:hover], [.x_&]
  if (v.n > 1 && v.p[0] == '@') return true;                           // container queries: @md, @[300px]/name
  Span parts[3];
  u32 nparts = segment(v, '/', parts, 3);
  if (nparts > 2) return false;
  Span base = parts[0];
  bool modifier = nparts == 2;
  for (const char* r : kFunctionalVariants) {
    u32 rn = length(r);
    if (!(base.n > rn + 1 && starts(base, r) && base.p[rn] == '-')) continue;
    Span value{base.p + rn + 1, base.n - rn - 1};
    Span root{r, rn};
    if (same(root, "group") || same(root, "peer")) return variant_known(value);
    if (modifier) return false;
    if (same(root, "not") || same(root, "in") || same(root, "has"))
      return (value.n >= 2 && value.p[0] == '[' && value.p[value.n - 1] == ']') || variant_known(value);
    return true;  // aria-*, data-*, nth-*, supports-*, max-*, min-*: values checked at run time
  }
  return false;
}

// What is wrong with one class: 0 nothing; 1 the utility (or the whole class); 2 the variant *bad.
enum Problem : u8 { kKnown, kUnknownClass, kUnknownVariant };
constexpr Problem class_problem(Span token, Span* bad) {
  if (same(token, "typeset")) return kKnown;
  Span parts[25];
  u32 n = segment(token, ':', parts, 25);
  *bad = token;
  if (n > 25) return kUnknownClass;
  Span base = parts[n - 1];
  if (base.n && base.p[base.n - 1] == '!') base.n--;
  else if (base.n && base.p[0] == '!') base = {base.p + 1, base.n - 1};
  // Marker classes (group, peer, group/name, peer/name, dark) style nothing by themselves.
  if (same(base, "group") || same(base, "peer") || same(base, "dark") || starts(base, "group/") ||
      starts(base, "peer/"))
    return kKnown;
  if (!utility_known(base)) return kUnknownClass;
  for (u32 i = 0; i + 1 < n; i++) {
    if (!variant_known(parts[i])) {
      *bad = parts[i].n ? parts[i] : token;
      return kUnknownVariant;
    }
  }
  return kKnown;
}

// The first unknown class of a class string (*bad: the class or its variant), or kKnown. Tests call
// it at run time; literals get it at compile time through Classes.
constexpr Problem first_problem(Span s, Span* bad) {
  for (u32 i = 0; i < s.n;) {
    while (i < s.n && is_space(s.p[i])) i++;
    u32 start = i;
    while (i < s.n && !is_space(s.p[i])) i++;
    if (i == start) continue;
    Problem p = class_problem({s.p + start, i - start}, bad);
    if (p != kKnown) return p;
  }
  return kKnown;
}

// Edit distance (insertions, deletions, substitutions) up to 3; longer names do not get suggestions.
constexpr u32 distance(Span a, Span b) {
  if (a.n > 40 || b.n > 40 || a.n + 2 < b.n || b.n + 2 < a.n) return 3;
  u32 row[41] = {};
  for (u32 j = 0; j <= b.n; j++) row[j] = j;
  for (u32 i = 1; i <= a.n; i++) {
    u32 diag = row[0];
    row[0] = i;
    for (u32 j = 1; j <= b.n; j++) {
      u32 up = row[j], best = diag + (a.p[i - 1] != b.p[j - 1]);
      if (up + 1 < best) best = up + 1;
      if (row[j - 1] + 1 < best) best = row[j - 1] + 1;
      row[j] = best;
      diag = up;
    }
  }
  return row[b.n] < 3 ? row[b.n] : 3;
}
constexpr const char* closest(Span s, u32 kinds) {
  if (!s.n) return nullptr;
  const char* best = nullptr;
  u32 d = 3;
  for (const Slot& e : kTable.slots) {
    if (!e.s || !(e.kinds & kinds)) continue;
    u32 k = distance(s, {e.s, e.len});
    if (k < d) d = k, best = e.s;
  }
  return best;
}
// A suggestion for an unknown utility: the closest static name or root, else the closest root to
// the part before a dash (`bgg` of `bgg-muted`: `bg`).
constexpr const char* suggest_utility(Span token) {
  Span parts[25];
  u32 n = segment(token, ':', parts, 25);
  Span base = n <= 25 ? parts[n - 1] : token;
  if (base.n && base.p[base.n - 1] == '!') base.n--;
  else if (base.n && base.p[0] == '!') base = {base.p + 1, base.n - 1};
  if (base.n > 1 && base.p[0] == '-' && base.p[1] != '-') base = {base.p + 1, base.n - 1};
  if (const char* s = closest(base, kStatic | kRoot | kSpecial)) return s;
  for (u32 i = 1; i < base.n; i++)
    if (base.p[i] == '-')
      if (const char* s = closest({base.p, i}, kRoot)) return s;
  return nullptr;
}

// The compile errors: calling these from constant evaluation fails (unknown_class_in_literal and
// unknown_variant_in_literal have no definition, and are never called at run time), and the
// compiler's note prints the arguments: the class (an offset into the literal and a length) and
// the closest known name or null.
void unknown_class_in_literal();
void unknown_variant_in_literal();
struct BadClass {
  const char* at;
  u32 len;
};
constexpr void unknown_class(BadClass bad, const char* did_you_mean) {
  (void)did_you_mean;
  if (bad.at) unknown_class_in_literal();
}
constexpr void unknown_variant(BadClass bad, const char* did_you_mean) {
  (void)did_you_mean;
  if (bad.at) unknown_variant_in_literal();
}

constexpr void check_literal(const char* s, u32 n) {
  Span bad;
  Problem p = first_problem({s, n}, &bad);
  if (p == kUnknownClass) unknown_class({bad.p, bad.n}, suggest_utility(bad));
  if (p == kUnknownVariant) unknown_variant({bad.p, bad.n}, closest(bad, kVariant));
}

}  // namespace class_check

// A class string: what div(classes, ...), Element::classes and classes_compile take. From a
// literal it is checked at compile time and carries its hash (hash != 0: a checked literal, static
// storage); from a Str it is a run-time string (hash 0), compiled and checked when used.
//   div("flex items-center gap-2", ...)       checked, hashed at compile time
//   constexpr Classes kRow = "flex h-8 px-2";    the same for a named constant
//   div(props.classes, ...)                   a Str: the run-time path
struct Classes {
  const char* ptr = nullptr;
  u32 len_ = 0;
  u32 hash = 0;  // HashMap<Str>::hash32 of the text for a checked literal; 0 otherwise

  constexpr Classes() = default;
  constexpr Classes(Str s) : ptr(s.ptr), len_((u32)s.len()) {}
  template<usize N>
  consteval Classes(const char (&lit)[N])
      : ptr(lit), len_((u32)(N - 1)), hash(hash_fold32(hash_bytes_constexpr(lit, N - 1))) {
    class_check::check_literal(lit, (u32)(N - 1));
  }
  constexpr operator Str() const { return Str(ptr, len_); }
  constexpr Str str() const { return Str(ptr, len_); }
  IW_INLINE constexpr usize len() const { return len_; }
  constexpr bool empty() const { return len_ == 0; }
  constexpr char operator[](usize i) const { return ptr[i]; }

  friend bool operator==(Classes a, Str b) { return a.str() == b; }
  // Classes == Classes (a template, so a literal operand takes the Str overload above unambiguously).
  template<typename T>
    requires(__is_same(T, Classes))
  friend bool operator==(Classes a, const T& b) {
    return (a.ptr == b.ptr && a.len_ == b.len_) || a.str() == b.str();
  }
};
static_assert(sizeof(Classes) == sizeof(Str), "Classes replaces Str fields in Element and ElementNode");

}  // namespace iw::ui
