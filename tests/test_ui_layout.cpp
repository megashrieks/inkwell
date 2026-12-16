// Layout engine (ui/layout.h): browser-verified fixtures (tests/layout/*.html, generated into
// layout_cases.inc by tools/layout_fixtures.ps1), unit tests with a deterministic text measurer,
// incremental layout and benchmarks.
//
// Styles are written as CSS declarations ("display:flex;width:100px") and parsed by a small
// test-only parser into Style structs: the same inline styles the fixtures were measured with in a
// real browser.
#include "ui/layout.h"
#include "ui/events.h"
#include "ui/paint.h"
#include "ui/cascade.h"  // style generations (sweeps)
#include "ui/testing.h"

#include <stdio.h>
#include <stdlib.h>

namespace iw::ui::layout_test {

// ------------------------------------------------------------------------------------------
// CSS declarations to Style (test only)

static bool space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
static Str trim(Str s) {
  while (s.len() && space(s[0])) s = sub(s, 1);
  while (s.len() && space(s[s.len() - 1])) s = {s.ptr, s.len() - 1};
  return s;
}

// Splits at top-level separators (outside parentheses). Empty parts are skipped for spaces.
static u32 split(Str s, char sep, Str* out, u32 max) {
  u32 n = 0;
  i32 depth = 0;
  usize start = 0;
  for (usize i = 0; i <= s.len(); i++) {
    char c = i < s.len() ? s[i] : sep;
    if (c == '(') depth++;
    if (c == ')') depth--;
    bool cut = i == s.len() || (depth == 0 && (sep == ' ' ? space(c) : c == sep));
    if (!cut) continue;
    Str part = trim(sub(s, start, i - start));
    if ((part.len() || sep != ' ') && n < max) out[n++] = part;
    start = i + 1;
  }
  return n;
}

static bool number(Str s, f32* out, Str* unit) {
  char buf[64];
  if (s.len() == 0 || s.len() >= sizeof buf) return false;
  memcpy(buf, s.ptr, s.len());
  buf[s.len()] = 0;
  char* end = nullptr;
  f64 v = strtod(buf, &end);
  if (end == buf) return false;
  *out = (f32)v;
  *unit = Str(s.ptr + (end - buf), s.len() - (usize)(end - buf));
  return true;
}

static bool length_term(Str s, Length* l, f32 sign) {
  f32 v;
  Str unit;
  if (!number(s, &v, &unit)) return false;
  if (unit == "px" || (unit.empty() && v == 0)) l->px += sign * v;
  else if (unit == "%") l->pct += sign * v, l->zero_pct = l->pct == 0;
  else if (unit == "rem") l->px += sign * v * 16;
  else return false;
  return true;
}

static bool length(Str s, Length* out) {
  s = trim(s);
  if (s == "auto") return *out = len_auto(), true;
  if (s == "none") return *out = len_none(), true;
  if (s == "min-content") return *out = {0, 0, LenKind::MinContent}, true;
  if (s == "max-content") return *out = {0, 0, LenKind::MaxContent}, true;
  if (s == "fit-content") return *out = {0, 0, LenKind::FitContent}, true;
  Length l = {0, 0, LenKind::Fixed};
  if (starts_with(s, "calc(") && ends_with(s, ")")) {
    Str parts[16];
    u32 n = split(sub(s, 5, s.len() - 6), ' ', parts, 16);
    f32 sign = 1;
    for (u32 i = 0; i < n; i++) {
      if (parts[i] == "+") sign = 1;
      else if (parts[i] == "-") sign = -1;
      else if (!length_term(parts[i], &l, sign)) return false;
      else sign = 1;
    }
    *out = l;
    return true;
  }
  if (!length_term(s, &l, 1)) return false;
  *out = l;
  return true;
}

static bool breadth(Str s, Breadth* b) {
  s = trim(s);
  f32 v;
  Str unit;
  if (s == "auto") b->kind = BreadthKind::Auto;
  else if (s == "min-content") b->kind = BreadthKind::MinContent;
  else if (s == "max-content") b->kind = BreadthKind::MaxContent;
  else if (starts_with(s, "fit-content(") && ends_with(s, ")")) {
    b->kind = BreadthKind::FitContent;
    return length(sub(s, 12, s.len() - 13), &b->len);
  } else if (ends_with(s, "fr") && number(s, &v, &unit) && unit == "fr") {
    b->kind = BreadthKind::Fr;
    b->fr = v;
  } else {
    b->kind = BreadthKind::Length;
    return length(s, &b->len) && b->len.kind == LenKind::Fixed;
  }
  return true;
}

static bool track(Str s, Track* t) {
  if (starts_with(s, "minmax(") && ends_with(s, ")")) {
    Str p[2];
    if (split(sub(s, 7, s.len() - 8), ',', p, 2) != 2) return false;
    return breadth(p[0], &t->min) && breadth(p[1], &t->max);
  }
  Breadth b;
  if (!breadth(s, &b)) return false;
  if (b.kind == BreadthKind::Fr || b.kind == BreadthKind::FitContent) {
    t->min = {};
    t->max = b;
  } else {
    t->min = t->max = b;
  }
  return true;
}

static bool track_list(Str s, Arena& a, const TrackList** out) {
  s = trim(s);
  if (s == "none") return *out = nullptr, true;
  Track tracks[256];
  TrackList tl;
  Str parts[64];
  u32 n = split(s, ' ', parts, 64);
  u32 count = 0;
  for (u32 i = 0; i < n; i++) {
    Str p = parts[i];
    if (starts_with(p, "[")) continue;  // line names
    if (starts_with(p, "repeat(") && ends_with(p, ")")) {
      Str args[2];
      if (split(sub(p, 7, p.len() - 8), ',', args, 2) != 2) return false;
      Str inner[32];
      u32 m = split(args[1], ' ', inner, 32);
      Track group[32];
      u32 gn = 0;
      for (u32 j = 0; j < m; j++)
        if (!starts_with(inner[j], "[") && !track(inner[j], &group[gn++])) return false;
      if (args[0] == "auto-fill" || args[0] == "auto-fit") {
        tl.repeat_at = (u16)count;
        tl.repeat_count = (u16)gn;
        tl.repeat_fit = args[0] == "auto-fit";
        for (u32 j = 0; j < gn; j++) tracks[count++] = group[j];
      } else {
        f32 reps;
        Str unit;
        if (!number(args[0], &reps, &unit) || !unit.empty()) return false;
        for (u32 r = 0; r < (u32)reps; r++)
          for (u32 j = 0; j < gn; j++) tracks[count++] = group[j];
      }
      continue;
    }
    if (!track(p, &tracks[count++])) return false;
  }
  Track* mem = arena_array<Track>(a, count ? count : 1);
  memcpy((void*)mem, tracks, count * sizeof(Track));
  TrackList* l = arena_new<TrackList>(a);
  *l = tl;
  l->tracks = mem;
  l->count = (u16)count;
  *out = l;
  return true;
}

static bool grid_line(Str s, GridLine* g) {
  s = trim(s);
  *g = {};
  if (s == "auto") return true;
  f32 v;
  Str unit;
  if (starts_with(s, "span ")) {
    if (!number(trim(sub(s, 5)), &v, &unit) || !unit.empty()) return false;
    g->span = (i16)v;
    return true;
  }
  if (!number(s, &v, &unit) || !unit.empty()) return false;
  g->line = (i16)v;
  return true;
}

static bool align(Str s, Align* a) {
  s = trim(s);
  static const struct {
    const char* name;
    Align value;
  } kAligns[] = {
      {"auto", Align::Auto},        {"normal", Align::Normal},
      {"start", Align::Start},      {"end", Align::End},
      {"left", Align::Start},       {"right", Align::End},
      {"flex-start", Align::FlexStart}, {"flex-end", Align::FlexEnd},
      {"center", Align::Center},    {"baseline", Align::Baseline},
      {"first baseline", Align::Baseline}, {"last baseline", Align::LastBaseline},
      {"stretch", Align::Stretch},  {"space-between", Align::SpaceBetween},
      {"space-around", Align::SpaceAround}, {"space-evenly", Align::SpaceEvenly},
  };
  for (const auto& k : kAligns)
    if (s == cstr(k.name)) return *a = k.value, true;
  return false;
}

static bool overflow(Str s, Overflow* o) {
  if (s == "visible") *o = Overflow::Visible;
  else if (s == "hidden") *o = Overflow::Hidden;
  else if (s == "clip") *o = Overflow::Clip;
  else if (s == "scroll") *o = Overflow::Scroll;
  else if (s == "auto") *o = Overflow::Auto;
  else return false;
  return true;
}

// 1 to 4 values in CSS box order (top right bottom left).
static bool box4(Str v, Length* out) {
  Str p[4];
  u32 n = split(v, ' ', p, 4);
  Length l[4];
  for (u32 i = 0; i < n; i++)
    if (!length(p[i], &l[i])) return false;
  if (n == 1) l[1] = l[2] = l[3] = l[0];
  else if (n == 2) l[2] = l[0], l[3] = l[1];
  else if (n == 3) l[3] = l[1];
  else if (n != 4) return false;
  for (u32 i = 0; i < 4; i++) out[i] = l[i];
  return true;
}

static bool border_width(Str v, f32* w) {
  Str p[4];
  u32 n = split(v, ' ', p, 4);
  for (u32 i = 0; i < n; i++) {
    Length l;
    if (length(p[i], &l) && l.kind == LenKind::Fixed && l.pct == 0) return *w = l.px, true;
  }
  return false;
}

static bool flex(Str v, LayoutStyle& s) {
  Str p[3];
  u32 n = split(v, ' ', p, 3);
  if (n == 1 && p[0] == "none") return s.flex_grow = 0, s.flex_shrink = 0, s.flex_basis = len_auto(), true;
  if (n == 1 && p[0] == "auto") return s.flex_grow = 1, s.flex_shrink = 1, s.flex_basis = len_auto(), true;
  if (n == 1 && p[0] == "initial") return s.flex_grow = 0, s.flex_shrink = 1, s.flex_basis = len_auto(), true;
  f32 nums[3];
  u32 nn = 0;
  Length basis = len_pct(0);
  bool has_basis = false;
  for (u32 i = 0; i < n; i++) {
    Str unit;
    f32 v2;
    if (number(p[i], &v2, &unit) && unit.empty() && !has_basis && nn < 2) nums[nn++] = v2;
    else if (length(p[i], &basis)) has_basis = true;
    else return false;
  }
  if (nn == 0) return false;
  s.flex_grow = nums[0];
  s.flex_shrink = nn > 1 ? nums[1] : 1;
  s.flex_basis = basis;
  return true;
}

// Parses declarations into st (which starts with the tag's defaults). Returns false and sets err
// for anything unsupported.
static bool parse_css(Str css, Style& st, Arena& a, String* err) {
  LayoutStyle& s = st.layout;
  Str decls[64];
  u32 n = split(css, ';', decls, 64);
  for (u32 i = 0; i < n; i++) {
    Str d = decls[i];
    if (d.empty()) continue;
    isize colon = find(d, ':');
    if (colon < 0) return err->appendf("bad declaration '%.*s'", (int)d.len(), d.ptr), false;
    Str k = trim(sub(d, 0, (usize)colon)), v = trim(sub(d, (usize)colon + 1));
    bool ok = true;
    if (k == "display") {
      static const struct {
        const char* name;
        Display value;
      } kDisplays[] = {{"block", Display::Block},           {"flex", Display::Flex},
                       {"grid", Display::Grid},             {"inline", Display::Inline},
                       {"inline-block", Display::InlineBlock}, {"inline-flex", Display::InlineFlex},
                       {"inline-grid", Display::InlineGrid}, {"contents", Display::Contents},
                       {"none", Display::None},             {"table", Display::Table},
                       {"inline-table", Display::InlineTable}, {"table-row-group", Display::TableRowGroup},
                       {"table-header-group", Display::TableHeaderGroup},
                       {"table-footer-group", Display::TableFooterGroup}, {"table-row", Display::TableRow},
                       {"table-cell", Display::TableCell}, {"table-caption", Display::TableCaption},
                       {"table-column", Display::TableColumn}, {"table-column-group", Display::TableColumnGroup}};
      ok = false;
      s.list_item = false;
      if (v == "list-item") s.display = Display::Block, s.list_item = true, ok = true;
      for (const auto& x : kDisplays)
        if (v == cstr(x.name)) s.display = x.value, ok = true;
    } else if (k == "list-style-type" || k == "list-style-position" || k == "list-style") {
      static const struct {
        const char* name;
        ListStyleType value;
      } kTypes[] = {{"none", ListStyleType::None}, {"disc", ListStyleType::Disc}, {"circle", ListStyleType::Circle},
                    {"square", ListStyleType::Square}, {"decimal", ListStyleType::Decimal},
                    {"decimal-leading-zero", ListStyleType::DecimalLeadingZero},
                    {"lower-roman", ListStyleType::LowerRoman}, {"upper-roman", ListStyleType::UpperRoman},
                    {"lower-alpha", ListStyleType::LowerAlpha}, {"upper-alpha", ListStyleType::UpperAlpha}};
      Str p[3];
      u32 m = split(v, ' ', p, 3);
      for (u32 j = 0; j < m && ok; j++) {
        if (p[j] == "inside" || p[j] == "outside") {
          st.text.list_inside = p[j] == "inside";
          continue;
        }
        ok = false;
        for (const auto& x : kTypes)
          if (p[j] == cstr(x.name)) st.text.list_type = x.value, ok = true;
      }
    } else if (k == "border-collapse") {
      ok = v == "collapse" || v == "separate";
      st.text.border_collapse = v == "collapse";
    } else if (k == "border-spacing") {
      Str p[2];
      u32 m = split(v, ' ', p, 2);
      Length a, b;
      ok = m >= 1 && length(p[0], &a) && length(p[m - 1], &b);
      st.text.border_spacing_x = a.px;
      st.text.border_spacing_y = b.px;
    } else if (k == "table-layout") {
      ok = v == "fixed" || v == "auto";
      s.table_fixed = v == "fixed";
    } else if (k == "caption-side") {
      ok = v == "top" || v == "bottom";
      st.text.caption_bottom = v == "bottom";
    } else if (k == "vertical-align") {
      static const struct {
        const char* name;
        VerticalAlign value;
      } kAligns[] = {{"baseline", VerticalAlign::Baseline}, {"top", VerticalAlign::Top},
                     {"middle", VerticalAlign::Middle},     {"bottom", VerticalAlign::Bottom}};
      for (const auto& x : kAligns)
        if (v == cstr(x.name)) s.vertical_align = x.value;
    } else if (k == "-iw-colspan" || k == "-iw-rowspan") {
      // Table cell spans (attributes in HTML): run_fixture sets them on the element.
    } else if (k == "position") {
      if (v == "static") s.position = Position::Static;
      else if (v == "relative") s.position = Position::Relative;
      else if (v == "absolute") s.position = Position::Absolute;
      else if (v == "fixed") s.position = Position::Fixed;
      else if (v == "sticky") s.position = Position::Sticky;
      else ok = false;
    } else if (k == "box-sizing") {
      s.box_sizing = v == "content-box" ? BoxSizing::ContentBox : BoxSizing::BorderBox;
    } else if (k == "flex-direction") {
      if (v == "row") s.flex_direction = FlexDirection::Row;
      else if (v == "row-reverse") s.flex_direction = FlexDirection::RowReverse;
      else if (v == "column") s.flex_direction = FlexDirection::Column;
      else if (v == "column-reverse") s.flex_direction = FlexDirection::ColumnReverse;
      else ok = false;
    } else if (k == "flex-wrap") {
      if (v == "nowrap") s.flex_wrap = FlexWrap::NoWrap;
      else if (v == "wrap") s.flex_wrap = FlexWrap::Wrap;
      else if (v == "wrap-reverse") s.flex_wrap = FlexWrap::WrapReverse;
      else ok = false;
    } else if (k == "flex-flow") {
      Str p[2];
      u32 m = split(v, ' ', p, 2);
      for (u32 j = 0; j < m && ok; j++) {
        String e2;
        Style tmp = st;
        String decl;
        decl.appendf("%s:%.*s", starts_with(p[j], "row") || starts_with(p[j], "column") ? "flex-direction" : "flex-wrap",
                     (int)p[j].len(), p[j].ptr);
        ok = parse_css(decl.str(), tmp, a, &e2);
        if (ok) st = tmp;
      }
    } else if (k == "flex") ok = flex(v, s);
    else if (k == "flex-grow") { Str u; ok = number(v, &s.flex_grow, &u); }
    else if (k == "flex-shrink") { Str u; ok = number(v, &s.flex_shrink, &u); }
    else if (k == "flex-basis") {
      ok = length(v, &s.flex_basis);
      if (v == "content") s.flex_basis = {0, 0, LenKind::MaxContent}, ok = true;
    }
    else if (k == "order") { f32 o; Str u; ok = number(v, &o, &u); s.order = (i32)o; }
    else if (k == "justify-content") ok = align(v, &s.justify_content);
    else if (k == "align-items") ok = align(v, &s.align_items);
    else if (k == "align-self") ok = align(v, &s.align_self);
    else if (k == "align-content") ok = align(v, &s.align_content);
    else if (k == "justify-items") ok = align(v, &s.justify_items);
    else if (k == "justify-self") ok = align(v, &s.justify_self);
    else if (k == "place-items") { Str p[2]; u32 m = split(v, ' ', p, 2); ok = align(p[0], &s.align_items) && align(p[m - 1], &s.justify_items); }
    else if (k == "place-self") { Str p[2]; u32 m = split(v, ' ', p, 2); ok = align(p[0], &s.align_self) && align(p[m - 1], &s.justify_self); }
    else if (k == "place-content") { Str p[2]; u32 m = split(v, ' ', p, 2); ok = align(p[0], &s.align_content) && align(p[m - 1], &s.justify_content); }
    else if (k == "overflow") {
      Str p[2];
      u32 m = split(v, ' ', p, 2);
      ok = m >= 1 && overflow(p[0], &s.overflow_x) && overflow(p[m - 1], &s.overflow_y);
    } else if (k == "overflow-x") ok = overflow(v, &s.overflow_x);
    else if (k == "overflow-y") ok = overflow(v, &s.overflow_y);
    else if (k == "scrollbar-width") {}
    else if (k == "width") ok = length(v, &s.width);
    else if (k == "height") ok = length(v, &s.height);
    else if (k == "min-width") ok = length(v, &s.min_width);
    else if (k == "min-height") ok = length(v, &s.min_height);
    else if (k == "max-width") ok = length(v, &s.max_width);
    else if (k == "max-height") ok = length(v, &s.max_height);
    else if (k == "aspect-ratio") {
      Str p[3];
      u32 m = split(v, ' ', p, 3);
      f32 x, y = 1;
      Str u;
      ok = number(p[0], &x, &u) && (m == 1 || (m == 3 && p[1] == "/" && number(p[2], &y, &u)));
      s.aspect_ratio = x / y;
    } else if (k == "top") ok = length(v, &s.inset[SideTop]);
    else if (k == "right") ok = length(v, &s.inset[SideRight]);
    else if (k == "bottom") ok = length(v, &s.inset[SideBottom]);
    else if (k == "left") ok = length(v, &s.inset[SideLeft]);
    else if (k == "inset") ok = box4(v, s.inset);
    else if (k == "margin") ok = box4(v, s.margin);
    else if (k == "margin-top") ok = length(v, &s.margin[SideTop]);
    else if (k == "margin-right") ok = length(v, &s.margin[SideRight]);
    else if (k == "margin-bottom") ok = length(v, &s.margin[SideBottom]);
    else if (k == "margin-left") ok = length(v, &s.margin[SideLeft]);
    else if (k == "padding") ok = box4(v, s.padding);
    else if (k == "padding-top") ok = length(v, &s.padding[SideTop]);
    else if (k == "padding-right") ok = length(v, &s.padding[SideRight]);
    else if (k == "padding-bottom") ok = length(v, &s.padding[SideBottom]);
    else if (k == "padding-left") ok = length(v, &s.padding[SideLeft]);
    else if (k == "border" || k == "border-width") {
      Length l[4];
      if (k == "border-width" && box4(v, l)) {
        for (u32 j = 0; j < 4; j++) s.border[j] = l[j].px;
      } else {
        f32 w;
        ok = border_width(v, &w);
        for (u32 j = 0; j < 4; j++) s.border[j] = w;
      }
    } else if (k == "border-top" || k == "border-top-width") ok = border_width(v, &s.border[SideTop]);
    else if (k == "border-right" || k == "border-right-width") ok = border_width(v, &s.border[SideRight]);
    else if (k == "border-bottom" || k == "border-bottom-width") ok = border_width(v, &s.border[SideBottom]);
    else if (k == "border-left" || k == "border-left-width") ok = border_width(v, &s.border[SideLeft]);
    else if (k == "gap") {
      Str p[2];
      u32 m = split(v, ' ', p, 2);
      ok = m >= 1 && length(p[0], &s.gap_row) && length(p[m - 1], &s.gap_column);
    } else if (k == "row-gap") ok = length(v, &s.gap_row);
    else if (k == "column-gap") ok = length(v, &s.gap_column);
    else if (k == "grid-template-columns") ok = track_list(v, a, &s.grid_template_columns);
    else if (k == "grid-template-rows") ok = track_list(v, a, &s.grid_template_rows);
    else if (k == "grid-auto-columns") ok = track_list(v, a, &s.grid_auto_columns);
    else if (k == "grid-auto-rows") ok = track_list(v, a, &s.grid_auto_rows);
    else if (k == "grid-auto-flow") {
      if (v == "row") s.grid_auto_flow = GridFlow::Row;
      else if (v == "column") s.grid_auto_flow = GridFlow::Column;
      else if (v == "row dense" || v == "dense") s.grid_auto_flow = GridFlow::RowDense;
      else if (v == "column dense") s.grid_auto_flow = GridFlow::ColumnDense;
      else ok = false;
    } else if (k == "grid-column" || k == "grid-row") {
      Str p[2];
      u32 m = split(v, '/', p, 2);
      GridLine a0, a1;
      ok = grid_line(p[0], &a0) && (m == 1 || grid_line(p[1], &a1));
      (k == "grid-column" ? s.grid_column_start : s.grid_row_start) = a0;
      (k == "grid-column" ? s.grid_column_end : s.grid_row_end) = a1;
    } else if (k == "grid-column-start") ok = grid_line(v, &s.grid_column_start);
    else if (k == "grid-column-end") ok = grid_line(v, &s.grid_column_end);
    else if (k == "grid-row-start") ok = grid_line(v, &s.grid_row_start);
    else if (k == "grid-row-end") ok = grid_line(v, &s.grid_row_end);
    else if (k == "text-align") {
      if (v == "left") st.text.align = TextAlign::Left;
      else if (v == "right") st.text.align = TextAlign::Right;
      else if (v == "center") st.text.align = TextAlign::Center;
      else if (v == "start") st.text.align = TextAlign::Start;
      else if (v == "end") st.text.align = TextAlign::End;
      else if (v == "justify") st.text.align = TextAlign::Justify;
      else ok = false;
    } else if (k == "white-space") {
      if (v == "nowrap") st.text.white_space = WhiteSpace::NoWrap;
      else if (v == "normal") st.text.white_space = WhiteSpace::Normal;
      else if (v == "pre") st.text.white_space = WhiteSpace::Pre;
      else ok = false;
    } else if (k == "font-size") {
      Length l;
      ok = length(v, &l);
      st.text.size = l.px;
    } else if (k == "line-height") {
      Length l;
      ok = length(v, &l);
      st.text.line_height = l.px;
    } else if (k == "font-family" || k == "contain") {
    } else {
      ok = false;
    }
    if (!ok) return err->appendf("unsupported '%.*s: %.*s'", (int)k.len(), k.ptr, (int)v.len(), v.ptr), false;
  }
  return true;
}

// ------------------------------------------------------------------------------------------
// Test trees and the mock text measurer

// Deterministic text: every character is size / 2 wide (8 px at 16 px), words break at spaces,
// lines are line_height tall with the baseline at 3/4 of the line.
static MeasuredText mock_measure(Element* el, f32 width) {
  const TextStyle& ts = el->style->text;
  f32 cw = ts.size * 0.5f, lh = ts.line_height;
  Str t = el->text;
  if (t.empty()) return {};
  bool nowrap = ts.white_space == WhiteSpace::NoWrap || ts.white_space == WhiteSpace::Pre;
  f32 maxw = 0, line = -1;
  u32 lines = 1;
  usize i = 0;
  while (i < t.len()) {
    usize j = i;
    while (j < t.len() && t[j] != ' ') j++;
    f32 w = (f32)(j - i) * cw;
    if (line < 0) line = w;
    else if (nowrap || width == kMaxContent || (width >= 0 && line + cw + w <= width + 0.001f)) line += cw + w;
    else {
      maxw = max(maxw, line);
      lines++;
      line = w;
    }
    i = j + 1;
  }
  maxw = max(maxw, line);
  return {{maxw, (f32)lines * lh}, lh * 0.75f, lines};
}

static StrutMetrics mock_metrics(const TextStyle& ts) { return {ts.size * 0.8f, ts.size * 0.2f}; }

struct TestTree {
  ArenaScope scope{scratch()};
  Array<Element*> all;
  HashMap<Str, const Style*> styles[2];  // interned like the style system does: by tag default and css
  LayoutStats stats;
  bool metrics = false;
  Fn<V2(Element*)> natural;
  Fn<void(Element*)> resized;
  String err;

  ~TestTree() {
    for (Element* e : all) {
      layout_release(e);
      heap_delete(e);
    }
  }
  Element* el(Str css, Tag tag = Tag::Div) {
    Element* e = heap_new<Element>();
    bool inl = tag == Tag::Span || tag == Tag::Text;
    const Style*& interned = styles[inl].get_or_add(css);
    if (!interned) {
      Style* st = arena_new<Style>(scratch());
      if (inl) st->layout.display = Display::Inline;
      st->text.line_height = 20;
      if (!parse_css(css, *st, scratch(), &err)) IW_PANIC("test style: %s", err.c_str());
      interned = st;
    }
    e->style = interned;
    e->tag = tag;
    all.push(e);
    return e;
  }
  template<typename... C> Element* node(const char* css, C*... kids) {
    Element* e = el(cstr(css));
    (append_child(e, kids), ...);
    return e;
  }
  template<typename... C> Element* span(const char* css, C*... kids) {
    Element* e = el(cstr(css), Tag::Span);
    (append_child(e, kids), ...);
    return e;
  }
  Element* text(const char* css, const char* txt) {
    Element* e = el(cstr(css), Tag::Text);
    e->text = cstr(txt);
    return e;
  }
  Element* leaf(const char* css, Tag tag) { return el(cstr(css), tag); }
  void run(Element* root, f32 vw = 800, f32 vh = 600) {
    Document doc;
    doc.root = root;
    doc.viewport = {vw, vh};
    LayoutContext ctx;
    ctx.measure_text = mock_measure;
    if (metrics) ctx.font_metrics = mock_metrics;
    ctx.natural_size = natural;
    ctx.resized = resized;
    ctx.stats = &stats;
    layout(&doc, ctx);
  }
};

TEST(ui_layout_query_width_vertical_padding) {
  TestTree t;
  Element* root = t.node("");
  constexpr u32 count = 1000;
  Style frame;
  frame.layout.width = frame.layout.height = len_px(100);
  for (u32 i = 0; i < count; ++i) {
    Element* e = t.node("");
    e->style = &frame;
    e->style_track.flags |= StyleFlagContainer;
    append_child(root, e);
  }
  iw_test_query_width_settlements = 0;
  t.run(root);
  EXPECT_EQ(iw_test_query_width_settlements, count);
  constexpr f32 tops[] = {2.f, 4.f, 1.f};
  for (f32 top : tops) {
    frame.layout.padding[SideTop] = len_px(top);
    for (Element* e = root->first; e; e = e->next) {
      layout_style_updated(e);
      mark_dirty(e, DirtyLayout);
    }
    t.stats = {};
    iw_test_query_width_settlements = 0;
    t.run(root);
    EXPECT(t.stats.runs >= count);
    EXPECT_EQ(root->first->rect.w(), 100.f);
    EXPECT_EQ(t.stats.query_width_changes, 0u);
    EXPECTF(!iw_test_query_width_settlements, "padding-top %.0f: %u settlements", top, iw_test_query_width_settlements);
  }
}

TEST(ui_layout_query_width_horizontal_inputs) {
  TestTree t;
  Element* e = t.node("");
  Style frame;
  frame.layout.width = frame.layout.height = len_px(100);
  e->style = &frame;
  e->style_track.flags |= StyleFlagContainer;
  auto check = [&](f32 viewport, u32 work, f32 width) {
    layout_style_updated(e);
    mark_dirty(e, DirtyLayout);
    iw_test_query_width_settlements = 0;
    t.run(e, viewport);
    EXPECT_EQ(iw_test_query_width_settlements, work);
    EXPECT_EQ(detail::layout_query_width(e), width);
  };
  check(200, 1, 100);
  ScrollbarStyle bars;
  bars.gutter = ScrollbarGutter::Stable;
  frame.scrollbar = &bars;
  frame.layout.overflow_x = Overflow::Scroll;
  check(200, 0, 100);
  frame.layout.overflow_x = Overflow::Visible;
  check(200, 0, 100);
  frame.layout.overflow_x = Overflow::Scroll;
  check(200, 0, 100);
  frame.layout.overflow_y = Overflow::Scroll;
  check(200, 1, 90);
  bars.size[0][1] = 0;  // lose and regain a side gutter without changing overflow policy
  check(200, 1, 100);
  bars.size[0][1] = 10;
  check(200, 1, 90);
  frame.layout.overflow_x = frame.layout.overflow_y = Overflow::Visible;
  check(200, 1, 100);
  frame.layout.padding[SideRight] = len_pct(10);
  check(200, 1, 80);
  frame.layout.height = len_px(90);
  check(200, 0, 80);
  check(300, 1, 70);
  frame.layout.border[SideLeft] = 4;
  check(300, 1, 66);
  frame.layout.padding[SideTop] = len_pct(5);
  frame.layout.padding[SideRight] = len_px(10);
  check(300, 1, 86);
  check(200, 0, 86);  // only the vertical percentage uses this basis
  bars.size[0][1] = 100;
  frame.layout.overflow_y = Overflow::Scroll;
  check(200, 1, 0);  // entering a scroller whose first scrollport has zero width
  frame.layout.height = len_px(80);
  check(200, 0, 0);
  frame.layout.overflow_y = Overflow::Visible;
  check(200, 1, 86);
}

// A rect as x, y, w, h.
static IW_INLINE Rect R(f32 x, f32 y, f32 w, f32 h) { return rect_xywh(x, y, w, h); }

// ------------------------------------------------------------------------------------------
// Browser fixtures

enum FxFlags : u8 { FxSkip = 1, FxScroll = 2 };

struct FxNode {
  i16 parent;  // -1: the fixture root (a child of the viewport-sized wrapper)
  u8 tag;      // 0 div, 1 span, 2 button, 3 single text line
  u8 flags;    // FxFlags
  const char* style;
  f32 x, y, w, h;  // expected border box relative to the parent's border box
  f32 scroll[6];   // FxScroll: requested x, y; expected clamped x, y; expected scroll_size w, h
};

// A list fixture element (tests/layout/lists.html): its text properties inherit from its parent like
// in the browser (the harness's body has font-size and line-height 0), and a list item gets a
// ::marker style (the item's text, white-space: pre).
static Element* fx_list_element(TestTree& t, Str css, Element* parent, Tag tag) {
  Element* e = heap_new<Element>();
  Style* st = arena_new<Style>(scratch());
  if (parent) st->text = parent->style->text;
  else st->text.size = 0, st->text.line_height = 0;
  if (tag == Tag::Span || tag == Tag::Text) st->layout.display = Display::Inline;
  if (!parse_css(css, *st, scratch(), &t.err)) IW_PANIC("fixture style: %s", t.err.c_str());
  e->style = st;
  e->tag = tag;
  if (st->layout.list_item) {
    Style* ms = arena_new<Style>(scratch());
    ms->layout.display = Display::Inline;
    ms->text = st->text;
    ms->text.white_space = WhiteSpace::Pre;
    PseudoStyles* ps = arena_new<PseudoStyles>(scratch());
    ps->marker = ms;
    e->set_pseudo(ps);
  }
  t.all.push(e);
  return e;
}

[[maybe_unused]] static void run_fixture(const char* name, f32 vw, f32 vh, f32 tol, const FxNode* nodes, u32 n) {
  TestTree t;
  bool lists = false;  // list fixtures: inherited text, font-size 0 and struts (lines as tall as line-height)
  for (u32 i = 0; i < n && !lists; i++) lists = find(cstr(nodes[i].style), "list-") >= 0;
  t.metrics = lists;
  String wrap_css;
  wrap_css.appendf("position:relative;width:%gpx;height:%gpx", (f64)vw, (f64)vh);
  Element* wrap = lists ? fx_list_element(t, wrap_css.str(), nullptr, Tag::Div) : t.el(wrap_css.str());
  Element** els = arena_array<Element*>(scratch(), n);
  for (u32 i = 0; i < n; i++) {
    constexpr Tag tags[] = {Tag::Div, Tag::Span, Tag::Button, Tag::Text};
    Element* parent = nodes[i].parent < 0 ? wrap : els[nodes[i].parent];
    els[i] = lists ? fx_list_element(t, cstr(nodes[i].style), parent, tags[nodes[i].tag])
                   : t.el(cstr(nodes[i].style), tags[nodes[i].tag]);
    if (find(cstr(nodes[i].style), "-iw-") >= 0) {
      Str decls[64];
      u32 nd = split(cstr(nodes[i].style), ';', decls, 64);
      Attr* attrs = arena_array<Attr>(scratch(), nd);
      u32 na = 0;
      for (u32 j = 0; j < nd; j++) {
        isize colon = find(decls[j], ':');
        if (colon < 0) continue;
        Str k = trim(sub(decls[j], 0, (usize)colon));
        if (k == "-iw-colspan" || k == "-iw-rowspan")
          attrs[na++] = {k == "-iw-colspan" ? Str("colspan") : Str("rowspan"), trim(sub(decls[j], (usize)colon + 1))};
      }
      els[i]->set_attrs({attrs, na});
    }
    if (nodes[i].tag == 3) els[i]->text = "H";
    append_child(nodes[i].parent < 0 ? wrap : els[nodes[i].parent], els[i]);
    if (nodes[i].flags & FxScroll) els[i]->set_scroll({nodes[i].scroll[0], nodes[i].scroll[1]});
  }
  t.run(wrap, vw, vh);
  for (u32 i = 0; i < n; i++) {
    const FxNode& f = nodes[i];
    if (f.flags & FxSkip) continue;
    Rect r = els[i]->rect;
    if (els[i]->style->layout.position == Position::Sticky) r = translate(r, layout_sticky_offset(els[i]));
    if (abs(r.x0 - f.x) > tol || abs(r.y0 - f.y) > tol || abs(r.w() - f.w) > tol || abs(r.h() - f.h) > tol) {
      ::iw::test::fail(__FILE__, __LINE__, "fixture %s node %u (%s): expected [%g %g %g %g], got [%g %g %g %g]", name, i,
                       f.style, (f64)f.x, (f64)f.y, (f64)f.w, (f64)f.h, (f64)r.x0, (f64)r.y0, (f64)r.w(), (f64)r.h());
    }
    if (f.flags & FxScroll) {
      Element* e = els[i];
      if (abs(e->scroll().x - f.scroll[2]) > 0.5f || abs(e->scroll().y - f.scroll[3]) > 0.5f ||
          abs(e->scroll_size().x - f.scroll[4]) > 0.5f || abs(e->scroll_size().y - f.scroll[5]) > 0.5f)
        ::iw::test::fail(__FILE__, __LINE__, "fixture %s node %u: expected scroll (%g, %g) size (%g, %g), got (%g, %g) size (%g, %g)",
                         name, i, (f64)f.scroll[2], (f64)f.scroll[3], (f64)f.scroll[4], (f64)f.scroll[5], (f64)e->scroll().x,
                         (f64)e->scroll().y, (f64)e->scroll_size().x, (f64)e->scroll_size().y);
    }
  }
}

#define FIXTURE(name, vw, vh, tol, ...)                                     \
  static const FxNode fx_##name[] = {__VA_ARGS__};                          \
  TEST(ui_layout_fx_##name) { run_fixture(#name, vw, vh, tol, fx_##name, IW_COUNT(fx_##name)); }

#include "layout_cases.inc"

// ------------------------------------------------------------------------------------------
// Unit tests

TEST(ui_layout_block_basics) {
  TestTree t;
  Element* a = t.node("height:50px");
  Element* b = t.node("width:100px;height:20px;padding:5px;border:2px solid");
  Element* c = t.node("box-sizing:content-box;width:100px;height:20px;padding:5px;border:2px solid");
  Element* root = t.node("padding:10px", a, b, c);
  t.run(root);
  EXPECT_EQ(root->rect, R(0, 0, 800, 10 + 50 + 20 + 34 + 10));
  EXPECT_EQ(a->rect, R(10, 10, 780, 50));
  EXPECT_EQ(b->rect, R(10, 60, 100, 20));
  EXPECT_EQ(c->rect, R(10, 80, 114, 34));
  EXPECT(!(root->dirty & (DirtyLayout | DirtyLayoutBelow)));
  EXPECT(a->dirty & DirtyPaint);
}

TEST(ui_layout_block_margins) {
  TestTree t;
  // Siblings collapse (max of positives plus min of negatives), auto margins center.
  Element* a = t.node("height:10px;margin-bottom:20px");
  Element* b = t.node("height:10px;margin-top:30px;margin-bottom:-5px");
  Element* c = t.node("height:10px;margin-top:15px;width:100px;margin-left:auto;margin-right:auto");
  Element* root = t.node("", a, b, c);
  t.run(root);
  EXPECT_EQ(a->rect, R(0, 0, 800, 10));
  EXPECT_EQ(b->rect, R(0, 40, 800, 10));
  EXPECT_EQ(c->rect, R(350, 60, 100, 10));
  // A first child's margin collapses through its parent's top; an empty block collapses through.
  TestTree u;
  Element* inner = u.node("height:10px;margin-top:20px");
  Element* outer = u.node("margin-top:5px", inner);
  Element* empty = u.node("margin-top:8px;margin-bottom:12px");
  Element* after = u.node("height:10px;margin-top:4px");
  Element* r2 = u.node("", outer, empty, after);
  u.run(r2);
  EXPECT_EQ(outer->rect, R(0, 20, 800, 10));
  EXPECT_EQ(inner->rect, R(0, 0, 800, 10));
  EXPECT_EQ(after->rect, R(0, 42, 800, 10));
  EXPECT_EQ(r2->rect.h(), 52);
}

TEST(ui_layout_text_wrap_and_lines) {
  TestTree t;
  // 8 px per character: "hello world" is 88 px wide on one line, 40 px at min-content.
  Element* tx = t.text("", "hello world foo");
  Element* p = t.node("width:100px", tx);
  Element* root = t.node("", p);
  t.run(root);
  EXPECT_EQ(tx->rect, R(0, 0, 88, 40));  // "hello world" / "foo"
  EXPECT_EQ(p->rect.h(), 40);
  EXPECT_EQ(p->baseline, 15);  // first line's baseline
  // Inline-blocks flow in lines and wrap; text-align centers each line.
  TestTree u;
  Element* i1 = u.node("display:inline-block;width:60px;height:10px");
  Element* i2 = u.node("display:inline-block;width:60px;height:20px");
  Element* i3 = u.node("display:inline-block;width:60px;height:10px");
  Element* box = u.node("width:150px;text-align:center", i1, i2, i3);
  u.run(u.node("", box));
  EXPECT_EQ(i1->rect, R(15, 10, 60, 10));  // baselines align: the 20 px item sets the line
  EXPECT_EQ(i2->rect, R(75, 0, 60, 20));
  EXPECT_EQ(i3->rect, R(45, 20, 60, 10));
  EXPECT_EQ(box->rect.h(), 30);
}

// A trimmed text's last baseline is one line height below the first per shown line after the
// first, counting at most 65,535 lines (the measure_text contract). At 70,000 lines and a 20 px
// line height it is 65,534 x 20 px below the first, both where the text is measured at its width
// (a: in a 200 px block) and where its max-content measure answers (b: in a shrink-to-fit block).
// Each block is an inline-block, whose last baseline places a one-line text on the line.
TEST(ui_layout_trimmed_last_baseline_counts_at_most_65535_lines) {
  TestTree t;
  Element* big[2] = {t.text("display:block", "lines"), t.text("display:block", "lines")};
  Style trimmed = *big[0]->style;
  trimmed.text_box_trim = TextBoxTrim::Both;
  big[0]->style = big[1]->style = &trimmed;
  Element* one[2] = {t.text("display:block", "one"), t.text("display:block", "one")};
  Element* root = t.node("",
                         t.node("", t.node("display:inline-block;width:200px", big[0]), t.node("display:inline-block", one[0])),
                         t.node("", t.node("display:inline-block", big[1]), t.node("display:inline-block", one[1])));
  struct Probe {
    Element* big[2];
    u32 sized[2] = {}, intrinsic[2] = {};  // measure_text calls at a width, at min- or max-content
  } probe{{big[0], big[1]}};
  Document doc;
  doc.root = root;
  doc.viewport = {800, 600};
  LayoutContext ctx;
  ctx.measure_text = [p = &probe](Element* el, f32 width) {
    MeasuredText m = mock_measure(el, width);
    for (u32 i = 0; i < 2; i++) {
      if (el != p->big[i]) continue;
      if (width >= 0) p->sized[i]++;
      else p->intrinsic[i]++;
      m.size.y = 70000 * el->style->text.line_height;  // 70,000 lines of one word: 40 px wide at every width
      m.lines = 70000;
    }
    return m;
  };
  layout(&doc, ctx);
  auto top = [](const Element* e) {
    f32 y = 0;
    for (; e; e = e->parent) y += e->rect.y0;
    return y;
  };
  static constexpr const char* kCase[2] = {"(a) in a 200 px block", "(b) in a shrink-to-fit block"};
  for (u32 i = 0; i < 2; i++) {
    f32 below = top(one[i]) + one[i]->baseline - top(big[i]) - big[i]->baseline;
    EXPECTF(below == 65534 * 20.0f, "%s: the last baseline is %.0f px below the first, expected 65,534 x 20 = 1310680",
            kCase[i], (f64)below);
  }
  EXPECTF(probe.sized[0] > 0 && probe.intrinsic[0] == 0, "%s: %u measures at a width, %u at min- or max-content", kCase[0],
          probe.sized[0], probe.intrinsic[0]);
  EXPECTF(probe.sized[1] == 0 && probe.intrinsic[1] > 0, "%s: %u measures at a width, %u at min- or max-content", kCase[1],
          probe.sized[1], probe.intrinsic[1]);
}

TEST(ui_layout_flex_basics) {
  TestTree t;
  Element* a = t.node("flex:1;height:20px");
  Element* b = t.node("width:50px;height:30px");
  Element* c = t.node("flex:2;min-width:200px");
  Element* row = t.node("display:flex;width:300px;gap:10px", a, b, c);
  t.run(t.node("", row));
  // Free space 300 - 50 - 20 = 230: c wants 153.3 but its min is 200, then a gets the rest.
  EXPECT_EQ(b->rect, R(a->rect.w() + 10, 0, 50, 30));
  EXPECT_EQ(c->rect.w(), 200);
  EXPECT_EQ(a->rect.w(), 30);
  EXPECT_EQ(c->rect.h(), 30);  // stretched
  EXPECT_EQ(a->rect.h(), 20);
  EXPECT_EQ(row->rect.h(), 30);
}

TEST(ui_layout_flex_column_center) {
  TestTree t;
  Element* a = t.node("width:40px;height:20px");
  Element* b = t.node("height:20px");
  Element* col = t.node("display:flex;flex-direction:column;align-items:center;justify-content:center;height:100px;width:200px", a, b);
  t.run(t.node("", col));
  EXPECT_EQ(a->rect, R(80, 30, 40, 20));
  EXPECT_EQ(b->rect, R(100, 50, 0, 20));
}

TEST(ui_layout_flex_basis_indefinite_column) {
  testing::Screen screen;
  screen.mount(+[]() {
    return div("flex max-h-80 w-64 flex-col p-0",
                  div("min-h-0 flex-1 overflow-auto p-1", div("h-8"), div("h-8"))->test_id("list"));
  });
  EXPECT_EQ(screen.box(screen.get_by_test_id("list")).h(), 72);
}

TEST(ui_layout_flex_basis_definite_column) {
  testing::Screen screen;
  screen.mount(+[]() {
    return div("flex h-80 w-64 flex-col p-0",
                  div("min-h-0 flex-1 overflow-auto p-1", div("h-8"), div("h-8"))->test_id("list"),
                  div("min-h-0 flex-1 p-1")->test_id("empty"));
  });
  EXPECT_EQ(screen.box(screen.get_by_test_id("list")).h(), 160);
  EXPECT_EQ(screen.box(screen.get_by_test_id("empty")).h(), 160);
}

TEST(ui_layout_flex_basis_zero_units) {
  testing::Screen screen;
  screen.mount(+[]() {
    return div("flex max-h-80 flex-col",
                  div("min-h-0 h-16 flex-[1_1_0%]", div("h-8"))->test_id("percent"),
                  div("min-h-0 flex-[1_1_0px]", div("h-8"))->test_id("pixels"));
  });
  EXPECT_EQ(screen.box(screen.get_by_test_id("percent")).h(), 32);
  EXPECT_EQ(screen.box(screen.get_by_test_id("pixels")).h(), 0);
}

TEST(ui_layout_flex_basis_stretched_column) {
  TestTree t;
  Element* a = t.node("flex:1;min-height:0", t.node("height:32px"));
  Element* b = t.node("flex:1;min-height:0");
  Element* col = t.node("display:flex;flex-direction:column", a, b);
  t.run(t.node("display:flex;height:32px", col));
  // Stretch gives the column its measured height, but the now-definite basis changes both items.
  EXPECT_EQ(a->rect.h(), 16);
  EXPECT_EQ(b->rect.h(), 16);
}

TEST(ui_layout_flex_basis_cached_stretch_after_gap_change) {
  TestTree t;
  Element* a = t.node("flex:1;min-height:0", t.node("height:32px"));
  Element* b = t.node("flex:1;min-height:0");
  Element* col = t.node("display:flex;flex-direction:column;width:64px", a, b);
  Element* row = t.node("display:flex;height:32px", col, t.node("width:16px"));
  const Style* no_gap = row->style;
  const Style* gaps[] = {no_gap, t.el("display:flex;height:32px;column-gap:4px")->style, no_gap};
  for (const Style* style : gaps) {
    row->style = style;
    mark_dirty(row, DirtyLayout);
    t.run(row);
    EXPECT_EQ(col->rect, R(0, 0, 64, 32));
    EXPECT_EQ(a->rect.h(), 16);
    EXPECT_EQ(b->rect.h(), 16);
  }
}

TEST(ui_layout_flex_basis_content_sized_nested_column) {
  TestTree t;
  Element* a = t.node("flex:1 1 50%;min-height:0", t.node("height:32px"));
  Element* b = t.node("flex:1 1 50%;min-height:0");
  Element* col = t.node("display:flex;flex-direction:column;min-height:0", a, b);
  Element* outer = t.node("display:flex;flex-direction:column;max-height:320px", col);
  t.run(outer);
  EXPECT_EQ(col->rect.h(), 32);
  EXPECT_EQ(a->rect.h(), 32);
  EXPECT_EQ(b->rect.h(), 0);
  outer->style = t.el("display:flex;flex-direction:column;max-height:24px")->style;
  mark_dirty(outer, DirtyLayout);
  t.run(outer);
  EXPECT_EQ(col->rect.h(), 24);
  EXPECT_EQ(a->rect.h(), 24);
  EXPECT_EQ(b->rect.h(), 0);

  // Stretching the outer column makes the nested item's post-flex height definite too.
  outer->style = t.el("display:flex;flex-direction:column;max-height:320px")->style;
  mark_dirty(outer, DirtyLayout);
  t.run(t.node("display:flex;height:32px", outer));
  EXPECT_EQ(col->rect.h(), 32);
  EXPECT_EQ(a->rect.h(), 16);
  EXPECT_EQ(b->rect.h(), 16);
}

TEST(ui_layout_flex_basis_shrink_before_item_max_height) {
  const char* capped[] = {"flex:1;min-height:0;max-height:60px",
                          "display:flex;flex-direction:column;flex:1;min-height:0;max-height:60px",
                          "display:grid;flex:1;min-height:0;max-height:60px"};
  for (const char* style : capped) {
    TestTree t;
    Element* a = t.node(style, t.node("height:100px"));
    Element* b = t.node("flex:1;min-height:0", t.node("height:100px"));
    t.run(t.node("display:flex;flex-direction:column;max-height:120px", a, b));
    EXPECT_EQ(a->rect.h(), 60);
    EXPECT_EQ(b->rect.h(), 60);
  }
}

TEST(ui_layout_flex_basis_shrunken_aspect_ratio) {
  TestTree t;
  Element* child = t.node("height:50%;min-height:50px");
  Element* square = t.node("width:100px;aspect-ratio:1", child);
  Element* next = t.node("height:20px;flex-shrink:0");
  Element* col = t.node("display:flex;flex-direction:column;max-height:70px", square, next);
  t.run(col);
  EXPECT_EQ(col->rect.h(), 70);
  EXPECT_EQ(child->rect.h(), 50);
  EXPECT_EQ(next->rect.y0, 50);
  EXPECT_EQ(next->rect.h(), 20);
  EXPECT_EQ(square->rect.y1, next->rect.y0);
}

TEST(ui_layout_flex_basis_content_sized_grid_gap) {
  const char* styles[] = {"display:grid;grid-template-rows:20px 20px;row-gap:50%;min-height:0",
                          "display:grid;grid-template-rows:20px 20px;row-gap:50%;min-height:0;max-height:1000px"};
  for (const char* style : styles) {
    TestTree t;
    Element* first = t.node("");
    Element* second = t.node("");
    Element* grid = t.node(style, first, second);
    t.run(t.node("display:flex;flex-direction:column", grid));
    EXPECT_EQ(grid->rect.h(), 40);
    EXPECT_EQ(first->rect.y1, 20);
    EXPECT_EQ(second->rect.y0, 40);
    EXPECT_EQ(second->rect.h(), 20);
  }
}

TEST(ui_layout_flex_basis_clamped_item_baseline) {
  TestTree t;
  Element* child = t.node("height:20px");
  Element* item = t.node("display:flex;min-height:60px;align-items:flex-end", child);
  Element* col = t.node("display:flex;flex-direction:column", item);
  t.run(col);
  EXPECT_EQ(item->rect.h(), 60);
  EXPECT_EQ(child->rect.y0, 40);
  EXPECT_EQ(item->baseline, 60);
  EXPECT_EQ(col->baseline, 60);
}

TEST(ui_layout_flex_basis_cached_inline_item_baseline) {
  TestTree t;
  t.metrics = true;
  Element* span = t.span("", t.node("display:inline-block;width:10px;height:40px"));
  Element* col = t.node("display:flex;flex-direction:column;width:100px", span);
  const Style* flex = col->style;
  t.run(col);
  EXPECT_NEAR(col->rect.h(), 45.2, 0.001);
  EXPECT_EQ(col->baseline, 40);
  col->style = t.el("width:100px")->style;
  mark_dirty(col, DirtyLayout);
  t.run(col);
  col->style = flex;
  mark_dirty(col, DirtyLayout);
  t.run(col);
  EXPECT_NEAR(col->rect.h(), 45.2, 0.001);
  EXPECT_EQ(col->baseline, 40);
}

TEST(ui_layout_flex_basis_unshrunk_aspect_ratio) {
  TestTree t;
  Element* child = t.node("height:50%", t.node("height:100px"));
  Element* square = t.node("width:100px;aspect-ratio:1", child);
  t.run(t.node("display:flex;flex-direction:column", square));
  EXPECT_EQ(square->rect.h(), 100);
  EXPECT_EQ(child->rect.h(), 50);
}

TEST(ui_layout_flex_basis_pinned_ratio_width) {
  TestTree t;
  Element* narrow = t.node("height:50%", t.node("height:100px"));
  Element* wide = t.node("height:50%", t.node("width:160px;height:100px"));
  const char* pinned = "align-self:flex-start;aspect-ratio:1;min-width:100px;max-width:100px;min-height:0";
  Element* first = t.node(pinned, narrow);
  Element* second = t.node(pinned, wide);
  Element* col = t.node("display:flex;flex-direction:column", first, second);
  t.run(col);
  EXPECT_EQ(first->rect, R(0, 0, 100, 100));
  EXPECT_EQ(second->rect, R(0, 100, 100, 100));
  EXPECT_EQ(narrow->rect.h(), 50);
  EXPECT_EQ(wide->rect.h(), 50);

  // The percentage uses the post-flex height, not the original ratio height.
  col->style = t.el("display:flex;flex-direction:column;max-height:120px")->style;
  mark_dirty(col, DirtyLayout);
  t.run(col);
  EXPECT_EQ(first->rect, R(0, 0, 100, 60));
  EXPECT_EQ(second->rect, R(0, 60, 100, 60));
  EXPECT_EQ(narrow->rect.h(), 30);
  EXPECT_EQ(wide->rect.h(), 30);
}

TEST(ui_layout_flex_basis_spanning_grid_gap) {
  TestTree t;
  Element* span = t.node("grid-row:1 / 3;grid-column:1;height:40px");
  Element* first = t.node("grid-row:1;grid-column:2");
  Element* second = t.node("grid-row:2;grid-column:2");
  Element* grid = t.node("display:grid;min-height:0;row-gap:50%", span, first, second);
  Element* col = t.node("display:flex;flex-direction:column", grid);
  const Style* uncapped = grid->style;
  const Style* caps[] = {uncapped, t.el("display:grid;min-height:0;row-gap:50%;max-height:1000px")->style, uncapped};
  for (const Style* cap : caps) {
    grid->style = cap;
    mark_dirty(grid, DirtyLayout);
    t.run(col);
    EXPECT_EQ(grid->rect.h(), 40);
    EXPECT_EQ(span->rect.h(), 40);
    EXPECT_EQ(first->rect.h(), 10);
    EXPECT_EQ(second->rect.y0, 30);
    EXPECT_EQ(second->rect.h(), 10);
  }
}

struct MinmaxGapTree {
  TestTree t;
  Element* span = t.node("grid-row:1 / 3;grid-column:1;height:40px");
  Element* first = t.node("grid-row:1;grid-column:2");
  Element* second = t.node("grid-row:2;grid-column:2");
  Element* grid = t.node("display:grid;min-height:0;row-gap:50%;grid-template-rows:minmax(10px,50px) minmax(20px,60px)",
                         span, first, second);
  Element* col = t.node("display:flex;flex-direction:column", grid);
  const Style* natural = grid->style;
  void check(const Style* style, f32 height, f32 row1, f32 start2, f32 row2, f32 col_height = -1) {
    if (grid->style != style) {
      grid->style = style;
      mark_dirty(grid, DirtyLayout);
    }
    t.run(col);
    EXPECT_EQ(col->rect.h(), col_height < 0 ? height : col_height);
    EXPECT_EQ(grid->rect.h(), height);
    EXPECT_EQ(span->rect.h(), 40);
    EXPECT_EQ(first->rect.h(), row1);
    EXPECT_EQ(second->rect.y0 - first->rect.y1, height * 0.5f);
    EXPECT_EQ(second->rect.y0, start2);
    EXPECT_EQ(second->rect.h(), row2);
  }
};

TEST(ui_layout_flex_basis_minmax_grid_gap) {
  MinmaxGapTree g;
  Style capped = *g.natural, binding = *g.natural, definite = *g.natural;
  capped.layout.max_height = len_px(1000);
  binding.layout.max_height = len_px(80);
  definite.layout.height = len_px(110);
  g.check(g.natural, 110, 50, 105, 60);
  g.check(&capped, 110, 50, 105, 60);
  g.check(g.natural, 110, 50, 105, 60);
  g.check(&definite, 110, 22.5f, 77.5f, 32.5f);
  g.check(&binding, 80, 15, 55, 25);
}

TEST(ui_layout_flex_basis_minmax_grid_grow_limit) {
  MinmaxGapTree g;
  const Style* auto_col = g.col->style;
  g.col->style = g.t.el("display:flex;flex-direction:column;min-height:200px")->style;
  auto grow = [&](f32 cap) {
    Style s = *g.natural;
    s.layout.flex_grow = 1;
    s.layout.max_height = len_px(cap);
    return s;
  };
  Style low = grow(109), equal = grow(110), high = grow(111), loose = grow(1000);
  g.check(&low, 109, 22.25f, 76.75f, 32.25f, 200);
  g.check(&equal, 110, 22.5f, 77.5f, 32.5f, 200);
  g.check(&high, 111, 22.75f, 78.25f, 32.75f, 200);
  g.check(&equal, 110, 22.5f, 77.5f, 32.5f, 200);
  g.check(&loose, 200, 45, 145, 55, 200);
  g.check(&equal, 110, 22.5f, 77.5f, 32.5f, 200);

  // Only the parent changes: the same 110px cap no longer limits any growth.
  g.col->style = auto_col;
  mark_dirty(g.col, DirtyLayout);
  g.check(&equal, 110, 50, 105, 60);
}

TEST(ui_layout_flex_basis_minmax_grid_content_with_height) {
  MinmaxGapTree g;
  Style specified = *g.natural;
  specified.layout.height = len_px(110);
  specified.layout.flex_basis = g.t.el("flex-basis:content")->style->layout.flex_basis;
  Style capped = specified;
  capped.layout.max_height = len_px(1000);
  g.check(&specified, 110, 22.5f, 77.5f, 32.5f);
  g.check(&capped, 110, 22.5f, 77.5f, 32.5f);
  g.check(&specified, 110, 22.5f, 77.5f, 32.5f);
}

TEST(ui_layout_flex_basis_minmax_grid_implicit_percentage) {
  MinmaxGapTree g;
  Style implicit = *g.natural;
  implicit.layout.grid_auto_rows = g.t.el("grid-auto-rows:50%")->style->layout.grid_auto_rows;
  Style capped = implicit;
  capped.layout.max_height = len_px(1000);
  const Style* toggle[] = {&implicit, &capped, &implicit};
  for (const Style* style : toggle) g.check(style, 110, 50, 105, 60);

  Element* third = g.t.node("grid-row:3;grid-column:2");
  append_child(g.grid, third);
  mark_dirty(g.grid, DirtyLayout);
  for (const Style* style : toggle) {
    g.check(style, 110, 10, 65, 20);
    EXPECT_EQ(third->rect.y0, 140);
    EXPECT_EQ(third->rect.h(), 55);
  }
}

TEST(ui_layout_flex_basis_shrink_to_fit_row) {
  testing::Screen screen;
  screen.mount(+[]() {
    return div("", div("inline-flex",
                             div("min-w-0 flex-1", div("w-16"))->test_id("wide"),
                             div("min-w-0 flex-1", div("w-8"))->test_id("narrow"))->test_id("row"));
  });
  EXPECT_EQ(screen.box(screen.get_by_test_id("row")).w(), 96);
  EXPECT_EQ(screen.box(screen.get_by_test_id("wide")).w(), 48);
  EXPECT_EQ(screen.box(screen.get_by_test_id("narrow")).w(), 48);
}

TEST(ui_layout_grid_basics) {
  TestTree t;
  Element* a = t.node("height:20px");
  Element* b = t.node("grid-column:span 2;height:30px");
  Element* c = t.node("");
  Element* g = t.node("display:grid;grid-template-columns:100px 1fr 2fr;gap:10px;width:400px", a, b, c);
  t.run(t.node("", g));
  // Columns: 100, 93.3, 186.7 (fr shares of 280). b spans columns 2-3; c wraps to the next row.
  EXPECT_EQ(a->rect, R(0, 0, 100, 20));  // a fixed height does not stretch
  EXPECT_NEAR(b->rect.w(), 290, 0.001);
  EXPECT_EQ(b->rect.h(), 30);
  EXPECT_EQ(c->rect, R(0, 40, 100, 0));
  EXPECT_EQ(g->rect.h(), 40);
}

TEST(ui_layout_grid_extreme_lines_and_spans) {
  // Negative / zero spans directly in LayoutStyle must not corrupt stride or produce invalid rects.
  {
    TestTree t;
    Element* neg = t.node("height:20px");
    Style neg_st = *neg->style;
    neg_st.layout.grid_column_start = {0, -5};
    neg_st.layout.grid_column_end = {0, -5};
    neg_st.layout.grid_row_start = {1, -3};
    neg->style = &neg_st;
    Element* zero = t.node("height:20px");
    Style zero_st = *zero->style;
    zero_st.layout.grid_column_start = {0, 0};
    zero_st.layout.grid_column_end = {0, 0};
    zero->style = &zero_st;
    Element* g = t.node("display:grid;grid-template-columns:100px 100px;width:200px", neg, zero);
    t.run(t.node("", g));
    EXPECT(isfinite(neg->rect.x0) && isfinite(neg->rect.x1) && neg->rect.w() >= 0);
    EXPECT(isfinite(zero->rect.x0) && isfinite(zero->rect.x1) && zero->rect.w() >= 0);
    EXPECT_EQ(neg->rect.w(), 100);
    EXPECT_EQ(zero->rect.w(), 100);
  }
  // Extreme opposing grid lines must clamp safely instead of allocating multi-GB occupancy or overflowing i32.
  {
    TestTree t;
    Element* a = t.node("width:10px;height:10px");
    Style sa = *a->style;
    sa.layout.grid_column_start = {-32768, 0};
    sa.layout.grid_row_start = {-32768, 0};
    a->style = &sa;
    Element* b = t.node("width:10px;height:10px");
    Style sb = *b->style;
    sb.layout.grid_column_start = {32767, 0};
    sb.layout.grid_row_start = {32767, 0};
    b->style = &sb;
    Element* g = t.node("display:grid;width:200px", a, b);
    t.run(t.node("", g));
    EXPECT(isfinite(a->rect.x0) && isfinite(a->rect.y0));
    EXPECT(isfinite(b->rect.x0) && isfinite(b->rect.y0));
    EXPECT(a->rect.x0 < b->rect.x0 && a->rect.y0 < b->rect.y0);
  }
  // Many row-fixed items with large column spans must stay bounded in stride and occupancy.
  {
    TestTree t;
    Element* g = t.node("display:grid;width:200px");
    Style s_item = *t.node("height:10px")->style;
    s_item.layout.grid_row_start = {1, 0};
    s_item.layout.grid_column_start = {0, 1000};
    s_item.layout.grid_column_end = {0, 1000};
    for (u32 i = 0; i < 16; i++) {
      Element* c = t.node("height:10px");
      c->style = &s_item;
      append_child(g, c);
    }
    t.run(t.node("", g));
    EXPECT(isfinite(g->rect.w()) && isfinite(g->rect.h()));
  }
  // Out-of-flow grid child with negative start line + end span must not read before gr.t[a][0].
  {
    TestTree t;
    Element* flow = t.node("width:50px;height:20px");
    Element* oof = t.node("position:absolute;left:0px;right:0px;top:0px;bottom:0px");
    Style so = *oof->style;
    so.layout.grid_column_start = {-10, 0};
    so.layout.grid_column_end = {0, 1};
    so.layout.grid_row_start = {-10, 0};
    so.layout.grid_row_end = {0, -2};
    oof->style = &so;
    Element* g = t.node("display:grid;position:relative;grid-template-columns:100px;width:100px;height:40px", flow, oof);
    t.run(t.node("", g));
    EXPECT(isfinite(oof->rect.x0) && isfinite(oof->rect.x1) && isfinite(oof->rect.y0) && isfinite(oof->rect.y1));
  }
}

TEST(ui_layout_grid_auto_placed_span_exceeds_explicit_tracks) {
  // Auto-placed spanning child wider than the explicit track count must widen stride, not spin.
  {
    testing::Screen screen;
    screen.mount(+[]() { return div("grid w-[200px]", div("col-span-2 h-5")->test_id("item"))->test_id("grid"); });
    Rect r = screen.box(screen.get_by_test_id("item"));
    EXPECT(isfinite(r.x0) && isfinite(r.x1) && isfinite(r.y0) && isfinite(r.y1));
    EXPECT_EQ(r.h(), 20);
    EXPECT_EQ(r.w(), 200);
  }
  {
    TestTree t;
    Element* a = t.node("grid-column:span 2;height:20px");
    Element* b = t.node("height:20px");
    Element* g = t.node("display:grid;grid-template-columns:100px;width:200px", a, b);
    t.run(t.node("", g));
    EXPECT(isfinite(a->rect.x0) && isfinite(a->rect.x1));
    EXPECT_EQ(a->rect.h(), 20);
    EXPECT_EQ(b->rect.y0, 20);
    EXPECT_EQ(b->rect.w(), 100);
  }
  // Column auto-flow with an auto-placed row-span-2 child and no explicit rows.
  {
    testing::Screen screen;
    screen.mount(
        +[]() { return div("grid grid-flow-col h-[80px] w-[200px]", div("row-span-2 w-10")->test_id("item")); });
    Rect r = screen.box(screen.get_by_test_id("item"));
    EXPECT(isfinite(r.x0) && isfinite(r.y0) && r.w() == 40 && r.h() > 0);
  }
}

TEST(ui_layout_grid_auto_repeat_nonfinite_gap_and_width) {
  // Cascade-finite percentage gaps/widths that overflow to +inf in layout must clamp without NaN->u32 UB.
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("grid w-[200px] gap-[2e38%] grid-cols-[repeat(auto-fill,20px)]", div("h-5")->test_id("a"))->test_id("g");
    });
    EXPECT_EQ(screen.get_by_test_id("g")->style->layout.gap_column.pct, 2e38f);
    Rect r = screen.box(screen.get_by_test_id("a"));
    EXPECT_EQ(r.w(), 20);
    EXPECT_EQ(r.h(), 20);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("grid w-[1e38%] grid-cols-[repeat(auto-fill,20px)]", div("h-5")->test_id("a"))->test_id("g");
    });
    EXPECT_EQ(screen.get_by_test_id("g")->style->layout.width.pct, 1e38f);
    Rect r = screen.box(screen.get_by_test_id("a"));
    EXPECT_EQ(r.w(), 20);
    EXPECT_EQ(r.h(), 20);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("grid w-[1e38%] grid-cols-[repeat(auto-fill,50%)]", div("h-5")->test_id("a"))->test_id("g");
    });
    EXPECT_EQ(screen.get_by_test_id("g")->style->layout.width.pct, 1e38f);
    Rect r = screen.box(screen.get_by_test_id("a"));
    EXPECT_EQ(r.h(), 20);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("grid w-[1e38%] grid-cols-[10%_repeat(auto-fill,20px)]", div("h-5")->test_id("a"))->test_id("g");
    });
    EXPECT_EQ(screen.get_by_test_id("g")->style->layout.width.pct, 1e38f);
    Rect r = screen.box(screen.get_by_test_id("a"));
    EXPECT_EQ(r.h(), 20);
  }
}

TEST(ui_layout_grid_inf_gap_single_track_no_nan) {
  // Single live track with gap resolving to +inf must not evaluate (+inf) * 0 = NaN in find_fr or min_contrib.
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("grid w-[200px] gap-[2e38%] grid-cols-[repeat(auto-fill,1fr)]", div("h-5")->test_id("a"))->test_id("g");
    });
    EXPECT_EQ(screen.get_by_test_id("g")->style->layout.gap_column.pct, 2e38f);
    Rect r = screen.box(screen.get_by_test_id("a"));
    EXPECT(isfinite(r.x0) && isfinite(r.y0));
    EXPECT_EQ(r.w(), 200);
    EXPECT_EQ(r.h(), 20);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("grid w-fit gap-[calc(3e38px+2e38%)] grid-cols-[minmax(auto,50px)]",
               div("min-w-0", div("w-[100px] h-5"))->test_id("a"))
          ->test_id("g");
    });
    EXPECT_EQ(screen.get_by_test_id("g")->style->layout.gap_column.px, 3e38f);
    EXPECT_EQ(screen.get_by_test_id("g")->style->layout.gap_column.pct, 2e38f);
    Rect g = screen.box(screen.get_by_test_id("g"));
    Rect r = screen.box(screen.get_by_test_id("a"));
    EXPECT_EQ(g.w(), 50);
    EXPECT_EQ(r.w(), 50);
    EXPECT_EQ(r.h(), 20);
  }
}

TEST(ui_layout_flex_inf_gap_single_item_no_nan) {
  // Single-item / single-line flex containers with gap resolving to +inf must not evaluate (+inf) * 0 = NaN.
  {
    testing::Screen screen;
    screen.mount(+[]() { return div("flex w-[200px] gap-[2e38%]", div("flex-1 h-5")->test_id("a"))->test_id("f"); });
    EXPECT_EQ(screen.get_by_test_id("f")->style->layout.gap_column.pct, 2e38f);
    Rect f = screen.box(screen.get_by_test_id("f"));
    Rect r = screen.box(screen.get_by_test_id("a"));
    EXPECT_EQ(f.w(), 200);
    EXPECT_EQ(f.h(), 20);
    EXPECT_EQ(r.x0, 0);
    EXPECT_EQ(r.w(), 200);
    EXPECT_EQ(r.h(), 20);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("flex flex-col w-[200px] gap-[calc(3e38px+2e38%)]", div("h-5")->test_id("a"))->test_id("f");
    });
    EXPECT_EQ(screen.get_by_test_id("f")->style->layout.gap_row.px, 3e38f);
    EXPECT_EQ(screen.get_by_test_id("f")->style->layout.gap_row.pct, 2e38f);
    Rect f = screen.box(screen.get_by_test_id("f"));
    Rect r = screen.box(screen.get_by_test_id("a"));
    EXPECT_EQ(f.w(), 200);
    EXPECT_EQ(f.h(), 20);
    EXPECT_EQ(r.y0, 0);
    EXPECT_EQ(r.w(), 200);
    EXPECT_EQ(r.h(), 20);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("flex flex-col w-[200px] h-[200px] gap-[2e38%]", div("flex-1")->test_id("a"))->test_id("f");
    });
    EXPECT_EQ(screen.get_by_test_id("f")->style->layout.gap_row.pct, 2e38f);
    Rect f = screen.box(screen.get_by_test_id("f"));
    Rect r = screen.box(screen.get_by_test_id("a"));
    EXPECT_EQ(f.w(), 200);
    EXPECT_EQ(f.h(), 200);
    EXPECT_EQ(r.y0, 0);
    EXPECT_EQ(r.w(), 200);
    EXPECT_EQ(r.h(), 200);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return el(Tag::Fieldset, "flex flex-col w-[200px] gap-[calc(3e38px+2e38%)]", el(Tag::Legend, "h-4")->test_id("leg"),
              div("h-5")->test_id("a"))
          ->test_id("fs");
    });
    EXPECT_EQ(screen.get_by_test_id("fs")->style->layout.gap_row.px, 3e38f);
    Rect fs = screen.box(screen.get_by_test_id("fs"));
    Rect leg = screen.box(screen.get_by_test_id("leg"));
    Rect r = screen.box(screen.get_by_test_id("a"));
    EXPECT_EQ(fs.h(), 36);
    EXPECT_EQ(leg.y0, 0);
    EXPECT_EQ(r.y0, 16);
    EXPECT_EQ(r.h(), 20);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return el(Tag::Fieldset, "flex flex-col w-[200px] h-[200px] gap-[2e38%]", el(Tag::Legend, "h-4 shrink-0")->test_id("leg"),
              div("flex-1")->test_id("a"))
          ->test_id("fs");
    });
    EXPECT_EQ(screen.get_by_test_id("fs")->style->layout.gap_row.pct, 2e38f);
    Rect fs = screen.box(screen.get_by_test_id("fs"));
    Rect leg = screen.box(screen.get_by_test_id("leg"));
    Rect r = screen.box(screen.get_by_test_id("a"));
    EXPECT_EQ(fs.h(), 200);
    EXPECT_EQ(leg.y0, 0);
    EXPECT_EQ(r.y0, 16);
    EXPECT_EQ(r.h(), 184);
  }
}

TEST(ui_layout_flex_inf_gap_multi_item_no_nan) {
  // Multi-item and multi-line flex containers with gaps overflowing to +inf must clamp gaps and stay finite.
  auto rect_finite = [](Rect r) { return isfinite(r.x0) && isfinite(r.y0) && isfinite(r.x1) && isfinite(r.y1); };
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("flex w-[200px] gap-[2e38%]", div("w-10 h-5")->test_id("a"), div("w-10 h-5")->test_id("b"))
          ->test_id("f");
    });
    EXPECT_EQ(screen.get_by_test_id("f")->style->layout.gap_column.pct, 2e38f);
    Rect f = screen.box(screen.get_by_test_id("f"));
    Rect a = screen.box(screen.get_by_test_id("a"));
    Rect b = screen.box(screen.get_by_test_id("b"));
    EXPECT(rect_finite(f));
    EXPECT(rect_finite(a));
    EXPECT(rect_finite(b));
    EXPECT_EQ(f.w(), 200);
    EXPECT_EQ(a.h(), 20);
    EXPECT_EQ(b.h(), 20);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("flex flex-col w-[200px] gap-[3e38px]", div("h-5")->test_id("a"), div("h-5")->test_id("b"),
               div("h-5")->test_id("c"))
          ->test_id("f");
    });
    EXPECT_EQ(screen.get_by_test_id("f")->style->layout.gap_row.px, 3e38f);
    Rect f = screen.box(screen.get_by_test_id("f"));
    Rect a = screen.box(screen.get_by_test_id("a"));
    Rect b = screen.box(screen.get_by_test_id("b"));
    Rect c = screen.box(screen.get_by_test_id("c"));
    EXPECT(rect_finite(f));
    EXPECT(rect_finite(a));
    EXPECT(rect_finite(b));
    EXPECT(rect_finite(c));
    EXPECT_EQ(a.w(), 200);
    EXPECT_EQ(a.h(), 20);
    EXPECT_EQ(b.w(), 200);
    EXPECT_EQ(b.h(), 20);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("flex flex-col w-[200px] h-[200px] gap-[2e38%]", div("h-5 shrink-0")->test_id("a"),
               div("h-5 shrink-0")->test_id("b"))
          ->test_id("f");
    });
    EXPECT_EQ(screen.get_by_test_id("f")->style->layout.gap_row.pct, 2e38f);
    Rect f = screen.box(screen.get_by_test_id("f"));
    Rect a = screen.box(screen.get_by_test_id("a"));
    Rect b = screen.box(screen.get_by_test_id("b"));
    EXPECT(rect_finite(f));
    EXPECT(rect_finite(a));
    EXPECT(rect_finite(b));
    EXPECT_EQ(a.w(), 200);
    EXPECT_EQ(a.h(), 20);
    EXPECT_EQ(b.w(), 200);
    EXPECT_EQ(b.h(), 20);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("flex flex-wrap w-[200px] gap-[calc(3e38px+2e38%)]", div("w-10 h-5")->test_id("a"),
               div("w-10 h-5")->test_id("b"), div("w-10 h-5")->test_id("c"))
          ->test_id("f");
    });
    EXPECT_EQ(screen.get_by_test_id("f")->style->layout.gap_column.px, 3e38f);
    EXPECT_EQ(screen.get_by_test_id("f")->style->layout.gap_column.pct, 2e38f);
    Rect f = screen.box(screen.get_by_test_id("f"));
    Rect a = screen.box(screen.get_by_test_id("a"));
    Rect b = screen.box(screen.get_by_test_id("b"));
    Rect c = screen.box(screen.get_by_test_id("c"));
    EXPECT(rect_finite(f));
    EXPECT(rect_finite(a));
    EXPECT(rect_finite(b));
    EXPECT(rect_finite(c));
    EXPECT_EQ(a.w(), 40);
    EXPECT_EQ(b.w(), 40);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return el(Tag::Fieldset, "flex flex-col w-[200px] gap-[3e38px]", el(Tag::Legend, "h-4")->test_id("leg"),
              div("h-5")->test_id("a"), div("h-5")->test_id("b"), div("h-5")->test_id("c"))
          ->test_id("fs");
    });
    EXPECT_EQ(screen.get_by_test_id("fs")->style->layout.gap_row.px, 3e38f);
    Rect fs = screen.box(screen.get_by_test_id("fs"));
    Rect leg = screen.box(screen.get_by_test_id("leg"));
    Rect a = screen.box(screen.get_by_test_id("a"));
    Rect b = screen.box(screen.get_by_test_id("b"));
    Rect c = screen.box(screen.get_by_test_id("c"));
    EXPECT(rect_finite(fs));
    EXPECT(rect_finite(leg));
    EXPECT(rect_finite(a));
    EXPECT(rect_finite(b));
    EXPECT(rect_finite(c));
    EXPECT_EQ(leg.y0, 0);
    EXPECT_EQ(a.y0, 16);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return el(Tag::Fieldset, "flex flex-col w-[200px] h-[200px] gap-[2e38%]", el(Tag::Legend, "h-4 shrink-0")->test_id("leg"),
              div("h-5 shrink-0")->test_id("a"), div("h-5 shrink-0")->test_id("b"))
          ->test_id("fs");
    });
    EXPECT_EQ(screen.get_by_test_id("fs")->style->layout.gap_row.pct, 2e38f);
    Rect fs = screen.box(screen.get_by_test_id("fs"));
    Rect leg = screen.box(screen.get_by_test_id("leg"));
    Rect a = screen.box(screen.get_by_test_id("a"));
    Rect b = screen.box(screen.get_by_test_id("b"));
    EXPECT(rect_finite(fs));
    EXPECT(rect_finite(leg));
    EXPECT(rect_finite(a));
    EXPECT(rect_finite(b));
    EXPECT_EQ(leg.y0, 0);
    EXPECT_EQ(a.y0, 16);
  }
}

TEST(ui_layout_grid_inf_gap_multi_track_no_nan) {
  // Multi-track grids with gaps resolving to +inf must not produce (+inf)-(+inf)=NaN in track positioning or item spans.
  auto rect_finite = [](Rect r) { return isfinite(r.x0) && isfinite(r.y0) && isfinite(r.x1) && isfinite(r.y1); };
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("grid w-[200px] gap-[calc(3e38px+2e38%)] content-center grid-cols-[100px]", div("h-5")->test_id("a"),
               div("h-5")->test_id("b"))
          ->test_id("g");
    });
    EXPECT_EQ(screen.get_by_test_id("g")->style->layout.gap_row.px, 3e38f);
    EXPECT_EQ(screen.get_by_test_id("g")->style->layout.gap_row.pct, 2e38f);
    Rect g = screen.box(screen.get_by_test_id("g"));
    Rect a = screen.box(screen.get_by_test_id("a"));
    Rect b = screen.box(screen.get_by_test_id("b"));
    EXPECT(rect_finite(g));
    EXPECT(rect_finite(a));
    EXPECT(rect_finite(b));
    EXPECT_EQ(a.w(), 100);
    EXPECT_EQ(a.h(), 20);
    EXPECT_EQ(b.w(), 100);
    EXPECT_EQ(b.h(), 20);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("grid w-[200px] h-[200px] gap-[2e38%] content-center grid-cols-[100px]", div("h-5")->test_id("a"),
               div("h-5")->test_id("b"))
          ->test_id("g");
    });
    EXPECT_EQ(screen.get_by_test_id("g")->style->layout.gap_row.pct, 2e38f);
    Rect g = screen.box(screen.get_by_test_id("g"));
    Rect a = screen.box(screen.get_by_test_id("a"));
    Rect b = screen.box(screen.get_by_test_id("b"));
    EXPECT(rect_finite(g));
    EXPECT(rect_finite(a));
    EXPECT(rect_finite(b));
    EXPECT_EQ(a.w(), 100);
    EXPECT_EQ(a.h(), 20);
    EXPECT_EQ(b.w(), 100);
    EXPECT_EQ(b.h(), 20);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("grid w-[200px] gap-[2e38%] grid-cols-[50px_50px]", div("col-span-2 h-5")->test_id("a"))->test_id("g");
    });
    EXPECT_EQ(screen.get_by_test_id("g")->style->layout.gap_column.pct, 2e38f);
    Rect g = screen.box(screen.get_by_test_id("g"));
    Rect a = screen.box(screen.get_by_test_id("a"));
    EXPECT(rect_finite(g));
    EXPECT(rect_finite(a));
    EXPECT_EQ(a.h(), 20);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("grid w-[200px] gap-[2e38%] grid-cols-[1fr_1fr]", div("h-5")->test_id("a"), div("h-5")->test_id("b"))
          ->test_id("g");
    });
    EXPECT_EQ(screen.get_by_test_id("g")->style->layout.gap_column.pct, 2e38f);
    Rect g = screen.box(screen.get_by_test_id("g"));
    Rect a = screen.box(screen.get_by_test_id("a"));
    Rect b = screen.box(screen.get_by_test_id("b"));
    EXPECT(rect_finite(g));
    EXPECT(rect_finite(a));
    EXPECT(rect_finite(b));
    EXPECT_EQ(a.h(), 20);
    EXPECT_EQ(b.h(), 20);
  }
}

TEST(ui_layout_resolve_px_inf_ref_no_nan) {
  // Pure-px lengths must not evaluate 0.0f * (+inf) = NaN when ref is non-finite.
  EXPECT_EQ(resolve(len_px(20), INFINITY), 20.0f);
  EXPECT_EQ(resolve(len_px(0), INFINITY), 0.0f);
  EXPECT_EQ(resolve(len_px(20), -INFINITY), 20.0f);
  auto rect_finite = [](Rect r) { return isfinite(r.x0) && isfinite(r.y0) && isfinite(r.x1) && isfinite(r.y1); };
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("grid w-[1e38%] grid-cols-[repeat(auto-fill,20px)]", div("h-5")->test_id("a"), div("h-5")->test_id("b"))
          ->test_id("g");
    });
    EXPECT_EQ(screen.get_by_test_id("g")->style->layout.width.pct, 1e38f);
    Rect a = screen.box(screen.get_by_test_id("a"));
    Rect b = screen.box(screen.get_by_test_id("b"));
    EXPECT(rect_finite(a));
    EXPECT(rect_finite(b));
    EXPECT_EQ(a.x0, 0);
    EXPECT_EQ(a.w(), 20);
    EXPECT_EQ(a.h(), 20);
    EXPECT_EQ(b.x0, 20);
    EXPECT_EQ(b.y0, 0);
    EXPECT_EQ(b.w(), 20);
    EXPECT_EQ(b.h(), 20);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("grid w-[1e38%] justify-center grid-cols-[repeat(auto-fill,20px)]", div("w-[20px] h-5")->test_id("a"))
          ->test_id("g");
    });
    EXPECT_EQ(screen.get_by_test_id("g")->style->layout.width.pct, 1e38f);
    Rect a = screen.box(screen.get_by_test_id("a"));
    EXPECT(rect_finite(a));
    EXPECT_EQ(a.w(), 20);
    EXPECT_EQ(a.h(), 20);
  }
}

TEST(ui_layout_flex_oof_static_pos_nonfinite_no_nan) {
  // Flex OOF static position must not evaluate 0 * (+inf) = NaN or fx * (+inf) = +inf.
  auto rect_finite = [](Rect r) { return isfinite(r.x0) && isfinite(r.y0) && isfinite(r.x1) && isfinite(r.y1); };
  {
    testing::Screen screen;
    screen.mount(
        +[]() { return div("flex w-[1e38%]", div("absolute w-[20px] h-5")->test_id("a"))->test_id("f"); });
    EXPECT_EQ(screen.get_by_test_id("f")->style->layout.width.pct, 1e38f);
    Rect a = screen.box(screen.get_by_test_id("a"));
    EXPECT(rect_finite(a));
    EXPECT_EQ(a.x0, 0);
    EXPECT_EQ(a.y0, 0);
    EXPECT_EQ(a.w(), 20);
    EXPECT_EQ(a.h(), 20);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("flex h-[1e38%] w-[200px]", div("absolute w-[20px] h-5")->test_id("a"))->test_id("f");
    });
    EXPECT_EQ(screen.get_by_test_id("f")->style->layout.height.pct, 1e38f);
    Rect a = screen.box(screen.get_by_test_id("a"));
    EXPECT(rect_finite(a));
    EXPECT_EQ(a.x0, 0);
    EXPECT_EQ(a.y0, 0);
    EXPECT_EQ(a.w(), 20);
    EXPECT_EQ(a.h(), 20);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("flex justify-center w-[1e38%]", div("absolute w-[20px] h-5")->test_id("a"))->test_id("f");
    });
    EXPECT_EQ(screen.get_by_test_id("f")->style->layout.width.pct, 1e38f);
    Rect a = screen.box(screen.get_by_test_id("a"));
    EXPECT(rect_finite(a));
    EXPECT_EQ(a.w(), 20);
    EXPECT_EQ(a.h(), 20);
  }
}

TEST(ui_layout_flex_reverse_nonfinite_phys_and_ch_no_nan) {
  // Reversed flex containers with non-finite axis size or (+inf)-(+inf) height/padding must stay NaN-free.
  auto rect_finite = [](Rect r) { return isfinite(r.x0) && isfinite(r.y0) && isfinite(r.x1) && isfinite(r.y1); };
  {
    testing::Screen screen;
    screen.mount(+[]() { return div("flex flex-row-reverse w-[1e38%]", div("w-[20px] h-5")->test_id("a")); });
    Rect a = screen.box(screen.get_by_test_id("a"));
    EXPECT(rect_finite(a));
    EXPECT_EQ(a.x0, 0);
    EXPECT_EQ(a.w(), 20);
    EXPECT_EQ(a.h(), 20);
  }
  {
    testing::Screen screen;
    screen.mount(
        +[]() { return div("flex flex-col-reverse h-[1e38%] w-[200px]", div("w-[20px] h-5")->test_id("a")); });
    Rect a = screen.box(screen.get_by_test_id("a"));
    EXPECT(rect_finite(a));
    EXPECT_EQ(a.y0, 0);
    EXPECT_EQ(a.w(), 20);
    EXPECT_EQ(a.h(), 20);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("flex flex-col-reverse w-[200px] h-[1e38%] p-[1e38%]", div("w-[20px] h-5")->test_id("a"));
    });
    Rect a = screen.get_by_test_id("a")->rect;
    EXPECT(!isnan(a.x0) && !isnan(a.y0) && !isnan(a.x1) && !isnan(a.y1));
  }
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("flex flex-col-reverse w-[200px] h-[1e38%] pb-[1e38%]", div("shrink-0 w-[20px] h-5")->test_id("a"));
    });
    Rect a = screen.box(screen.get_by_test_id("a"));
    EXPECT(rect_finite(a));
    EXPECT_EQ(a.y0, -20);
    EXPECT_EQ(a.w(), 20);
    EXPECT_EQ(a.h(), 20);
  }
}

TEST(ui_layout_grid_rtl_oof_nonfinite_width_no_nan) {
  // RTL grid OOF area flip must skip (+inf) - pos when the grid content width is non-finite.
  auto rect_finite = [](Rect r) { return isfinite(r.x0) && isfinite(r.y0) && isfinite(r.x1) && isfinite(r.y1); };
  testing::Screen screen;
  screen.mount(+[]() {
    return div("grid relative w-[1e38%] grid-cols-[20px_20px]",
             div("absolute col-start-1 col-end-2 left-0 w-[20px] h-5")->test_id("a"))
        ->attr("dir", "rtl");
  });
  Rect a = screen.box(screen.get_by_test_id("a"));
  EXPECT(rect_finite(a));
  EXPECT_EQ(a.x0, 0);
  EXPECT_EQ(a.w(), 20);
  EXPECT_EQ(a.h(), 20);
}

TEST(ui_layout_resolve_inf_pct_zero_ref_no_nan) {
  // resolve(Length, ref) must not evaluate (+inf) * 0 = NaN when pct is non-finite and ref is 0.
  EXPECT_EQ(resolve(len_pct(INFINITY), 0.0f), 0.0f);
  EXPECT_EQ(resolve(Length{10, INFINITY, LenKind::Fixed}, 0.0f), 10.0f);
  EXPECT_EQ(resolve(len_px(20), NAN), 20.0f);
  auto rect_finite = [](Rect r) { return isfinite(r.x0) && isfinite(r.y0) && isfinite(r.x1) && isfinite(r.y1); };
  {
    testing::Screen screen;
    screen.mount(+[]() { return div("w-[0px]", div("w-[1e39%] h-5")->test_id("a")); });
    Rect a = screen.box(screen.get_by_test_id("a"));
    EXPECT(rect_finite(a));
    EXPECT_EQ(a.w(), 0);
    EXPECT_EQ(a.h(), 20);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() { return div("w-[200px]", div("min-h-[1e39%] h-5")->test_id("a")); });
    Rect a = screen.box(screen.get_by_test_id("a"));
    EXPECT(rect_finite(a));
    EXPECT_EQ(a.w(), 200);
    EXPECT_EQ(a.h(), 20);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() { return div("flex flex-col w-[200px]", div("min-h-[1e39%] h-5")->test_id("a")); });
    Rect a = screen.box(screen.get_by_test_id("a"));
    EXPECT(rect_finite(a));
    EXPECT_EQ(a.w(), 200);
    EXPECT_EQ(a.h(), 20);
  }
}

TEST(ui_layout_fit_content_nonfinite_fr_and_flex_gap_finite) {
  // Intrinsic sizing must stay finite for non-finite flex contributions in find_fr and clamped flex_widths gaps.
  auto rect_finite = [](Rect r) { return isfinite(r.x0) && isfinite(r.y0) && isfinite(r.x1) && isfinite(r.y1); };
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("grid w-fit grid-cols-[minmax(0,1fr)]", div("w-[3e38px] px-[3e38px] h-5")->test_id("a"))->test_id("g");
    });
    EXPECT_EQ(screen.get_by_test_id("a")->style->layout.width.px, 3e38f);
    EXPECT_EQ(screen.get_by_test_id("a")->style->layout.padding[SideLeft].px, 3e38f);
    Rect g = screen.box(screen.get_by_test_id("g"));
    Rect a = screen.box(screen.get_by_test_id("a"));
    EXPECT(rect_finite(g));
    EXPECT_EQ(g.w(), 0);
    EXPECT_EQ(a.h(), 20);
  }
  {
    testing::Screen screen;
    screen.mount(+[]() {
      return div("flex w-fit gap-[calc(3e38px+2e38%)]", div("w-10 h-5")->test_id("a"), div("w-10 h-5")->test_id("b"),
               div("w-10 h-5")->test_id("c"))
          ->test_id("f");
    });
    EXPECT_EQ(screen.get_by_test_id("f")->style->layout.gap_column.px, 3e38f);
    EXPECT_EQ(screen.get_by_test_id("f")->style->layout.gap_column.pct, 2e38f);
    Rect f = screen.box(screen.get_by_test_id("f"));
    Rect a = screen.box(screen.get_by_test_id("a"));
    Rect b = screen.box(screen.get_by_test_id("b"));
    Rect c = screen.box(screen.get_by_test_id("c"));
    EXPECT(rect_finite(f));
    EXPECT(rect_finite(a));
    EXPECT(rect_finite(b));
    EXPECT(rect_finite(c));
    EXPECT_EQ(a.w(), 40);
    EXPECT_EQ(b.w(), 40);
    EXPECT_EQ(a.h(), 20);
    EXPECT_EQ(b.h(), 20);
  }
}

TEST(ui_layout_grid_auto_repeat_expanded_track_cap) {
  // Nested repeat(auto-fill, repeat(64, 1px)) must cap total expanded tracks to <= kMaxGridLine
  // rather than expanding 64 * 1000 = 64,000 tracks per axis and exhausting the scratch arena.
  testing::Screen screen;
  screen.mount(+[]() {
    return div("grid w-[100000px] h-[100000px] grid-cols-[repeat(auto-fill,repeat(64,1px))] "
                  "grid-rows-[repeat(auto-fill,repeat(64,1px))]",
                  div("col-[-2] row-[-2]")->test_id("last"));
  });
  Rect r = screen.box(screen.get_by_test_id("last"));
  EXPECT(isfinite(r.x0) && isfinite(r.y0));
  EXPECT(r.x0 < 1000 && r.y0 < 1000);
  EXPECT_EQ(r.w(), 1);
  EXPECT_EQ(r.h(), 1);
}

TEST(ui_layout_empty_block_collections) {
  for (int scroll = 0; scroll <= 1; ++scroll) {
    TestTree t;
    Element* root = t.node(scroll ? "height:240px;overflow:auto" : "height:240px");
    for (u32 i = 0; i < 1000; ++i) append_child(root, t.node("height:20px"));
    t.run(root, 300, 240);
    EXPECT_EQ(root->last->rect, R(0, 19980, 300, 20));
    layout_invalidate(root);
    t.stats = {};
    iw_test_box_collections[0] = iw_test_box_collections[1] = 0;
    t.run(root, 320, 240);
    EXPECT_EQ(root->last->rect, R(0, 19980, 320, 20));
    EXPECT_EQ(root->scroll_size().y, scroll ? 20000 : 0);
    EXPECT_EQ(t.stats.visits, 1001u);
    EXPECT_EQ(t.stats.runs, 1001u);
    EXPECT_EQ(iw_test_box_collections[0], 1u);
    EXPECT_EQ(iw_test_box_collections[1], 0u);
  }
}

TEST(ui_layout_empty_block_after_percentage_child) {
  TestTree t;
  Element* child = t.node("height:50%");
  Element* block = t.node("width:80px;min-height:40px", child);
  Element* root = t.node("display:flex;height:40px", block);
  t.run(root);
  EXPECT_EQ(child->rect.h(), 20);
  remove_child(child);
  layout_invalidate(root);
  t.stats = {};
  t.run(root);
  EXPECT_EQ(block->rect, R(0, 0, 80, 40));
  // With no percentage child left, stretching to the measured height reuses the result.
  EXPECT_EQ(t.stats.runs, 2u);
}

TEST(ui_layout_table_path_gate) {
  TestTree t;
  Element* root = t.node("");
  for (u32 i = 0; i < 1000; i++) append_child(root, t.node("height:1px"));
  auto paths = [&] {
    iw_test_table_layout_paths = 0;
    t.run(root);
    return iw_test_table_layout_paths;
  };
  EXPECT_EQ(paths(), 0u);
  EXPECT_EQ(root->rect.h(), 1000);
  layout_invalidate(root);
  EXPECT_EQ(paths(), 0u);
  root->style = t.node("width:max-content")->style;
  mark_dirty(root, DirtyLayout);
  u64 misses = t.stats.intrinsic_misses;
  EXPECT_EQ(paths(), 0u);
  EXPECT(t.stats.intrinsic_misses > misses);
  Element* cell = t.node("display:table-cell;height:9px");
  Element* wrap = t.node("display:contents", cell);
  append_child(root, wrap);
  mark_dirty(root, DirtyLayout);
  EXPECT(paths() > 0);
  EXPECT_EQ(cell->rect.y0, 1000);
  EXPECT_EQ(root->rect.h(), 1009);
  remove_child(wrap);
  mark_dirty(root, DirtyLayout);
  paths();  // retire the previous anonymous grid
  EXPECT_EQ(root->rect.h(), 1000);
  layout_invalidate(root);
  EXPECT_EQ(paths(), 0u);
}

TEST(ui_layout_table_anonymous_row_in_block) {
  TestTree t;
  Element* a = t.node("display:table-cell;width:20px;height:12px");
  Element* b = t.node("display:table-cell;width:20px;height:18px");
  Element* after = t.node("height:4px");
  t.run(t.node("padding:3px", a, b, after));
  EXPECT_EQ(a->rect, R(3, 3, 20, 18));
  EXPECT_EQ(b->rect, R(23, 3, 20, 18));
  EXPECT_EQ(after->rect.y0, 21);
}

TEST(ui_layout_table_warm_nested_scratch) {
  TestTree t;
  Element* inner_cell = t.node("display:table-cell;width:20px;height:7px;border-right:2px solid");
  Element* inner = t.node("display:table;border-collapse:collapse", t.node("display:table-row", inner_cell));
  Element* outer_cell = t.node("display:table-cell", inner);
  Element* outer = t.node("display:table", t.node("display:table-row", outer_cell));
  Element* root = t.node("", outer);
  auto relayout = [&] {
    layout_invalidate(root);
    t.run(root);
  };
  relayout();
  relayout();
  u64 before = heap_alloc_count();
  for (int i = 0; i < 4; i++) relayout();
  EXPECT_EQ(heap_alloc_count() - before, 0u);
  EXPECT_EQ(inner_cell->rect.h(), 7);
  EXPECT_EQ(outer_cell->rect.h(), inner->rect.h());
  REQUIRE(inner->table_borders());
  EXPECT_EQ(inner->table_borders()->segments.len, 1u);
}

TEST(ui_layout_table_empty_groups_stay_with_their_grid) {
  TestTree t;
  Element* empty = t.node("display:table-row-group");
  Element* first = t.node("display:table;width:40px", empty, t.node("display:table-cell"));
  Element* second = t.node("display:table;width:90px", t.node("display:table-cell"));
  t.run(t.node("", first, second));
  EXPECT_EQ(empty->rect.w(), 40);
}

TEST(ui_layout_table_cell_height_minimum) {
  TestTree t;
  Element* tall = t.node("height:30px");
  Element* short_cell = t.node("display:table-cell;height:10px", tall);
  Element* child = t.node("height:8px");
  Element* next = t.node("display:table-row", t.node("display:table-cell;height:40px;vertical-align:bottom", child));
  t.run(t.node("", t.node("display:table", t.node("display:table-row", short_cell), next)));
  EXPECT_EQ(next->rect.y0, 30);
  EXPECT_EQ(next->rect.h(), 40);
  EXPECT_EQ(child->rect.y0, 32);
}

TEST(ui_layout_table_cell_baseline_fallbacks) {
  TestTree t;
  Element* child = t.node("height:8px");
  Element* small = t.node("display:table-cell", child);
  Style super = *small->style;
  super.layout.vertical_align = VerticalAlign::Super;
  small->style = &super;
  Element* peer = t.node("display:table-cell", t.node("height:16px"));
  Element* table = t.node("display:table", t.node("display:table-row", small, peer));
  Element* top = t.node("display:table-cell;vertical-align:top", t.node("height:20px"));
  Element* other = t.node("display:table", t.node("display:table-row", top));
  t.run(t.node("", table, other));
  EXPECT_EQ(child->rect.y0, 8);
  EXPECT_EQ(other->baseline, 20);
}

FIXTURE(table_pct_fixed_overcommitted, 300, 100, 0.01f,
    {-1, 0, 0, "display:table;table-layout:fixed;width:100px", 0, 0, 100, 10},
    {0, 0, 0, "display:table-row", 0, 0, 100, 10},
    {1, 0, 0, "display:table-cell;width:80%;height:10px", 0, 0, 50, 10},
    {1, 0, 0, "display:table-cell;width:80%", 50, 0, 50, 10})

FIXTURE(table_pct_auto_intrinsic, 300, 100, 0.01f,
    {-1, 0, 0, "display:table", 0, 0, 200, 10},
    {0, 0, 0, "display:table-row", 0, 0, 200, 10},
    {1, 0, 0, "display:table-cell;width:50%;height:10px", 0, 0, 100, 10},
    {1, 0, 0, "display:table-cell;width:100px", 100, 0, 100, 10})

FIXTURE(table_pct_auto_spacing, 300, 100, 0.01f,
    {-1, 0, 0, "display:table;width:160px;border-spacing:4px", 0, 0, 160, 18},
    {0, 0, 0, "display:table-row", 4, 4, 152, 10},
    {1, 0, 0, "display:table-cell;width:50%;height:10px", 0, 0, 74, 10},
    {1, 0, 0, "display:table-cell;width:50%", 78, 0, 74, 10})

TEST(ui_layout_table_rtl_tracks_and_edges) {
  TestTree t;
  Element* content = t.node("height:10px");
  Element* first = t.node("display:table-cell;width:50px;border-left:6px solid", content);
  Element* second = t.node("display:table-cell;width:50px;border-right:2px solid");
  Element* table = t.node("display:table;table-layout:fixed;width:100px;border-collapse:collapse",
                          t.node("display:table-row", first, second));
  Attr dir{"dir", "rtl"};
  table->set_attrs({&dir, 1});
  t.run(t.node("", table));
  EXPECT_EQ(table->rect.w(), 100);
  EXPECT_EQ(first->rect, R(50, 0, 50, 10));
  EXPECT_EQ(second->rect, R(0, 0, 50, 10));
  EXPECT_EQ(content->rect, R(3, 0, 47, 10));
  REQUIRE(table->table_borders());
  REQUIRE_EQ(table->table_borders()->segments.len, 1u);
  const auto& segment = table->table_borders()->segments[0];
  EXPECT_EQ(segment.box, R(47, 0, 6, 10));
  EXPECT_EQ(segment.edge.owner, first);
  EXPECT_EQ(segment.edge.side, SideLeft);
}

TEST(ui_layout_table_rtl_inherited_change) {
  Document doc;
  Element root, table, group, a, b, c, cell;
  doc.root = &root;
  doc.viewport = {200, 80};
  table.classes = "table table-fixed w-[108px] border-spacing-[2px]";
  group.classes = "table-column-group";
  a.classes = "table-column w-[20px]";
  b.classes = "table-column w-[30px]";
  c.classes = "table-column w-[50px]";
  cell.classes = "table-cell h-[10px]";
  Attr span{"colspan", "2"}, dir{"dir", "rtl"};
  cell.set_attrs({&span, 1});
  append_child(&root, &table);
  append_child(&table, &group);
  append_child(&group, &a);
  append_child(&group, &b);
  append_child(&table, &c);
  append_child(&table, &cell);
  resolve_styles(&doc);
  layout(&doc, {});
  EXPECT_EQ(cell.rect, R(2, 2, 52, 10));
  root.set_attrs({&dir, 1});
  mark_dirty(&root, DirtyStyle);
  resolve_styles(&doc);
  layout(&doc, {});
  EXPECT_EQ(cell.rect, R(54, 2, 52, 10));
  EXPECT_EQ(group.rect, cell.rect);
  EXPECT_EQ(a.rect, R(32, 0, 20, 10));
  EXPECT_EQ(b.rect, R(0, 0, 30, 10));
  EXPECT_EQ(c.rect, R(2, 2, 50, 10));
  layout_release_tree(&root);
  Element* nodes[] = {&root, &table, &group, &a, &b, &c, &cell};
  for (Element* e : nodes) style_release(e);
}
TEST(ui_layout_table_track_update) {
  TestTree t;
  Element* a = t.node("display:table-cell;width:24px");
  Element* b = t.node("display:table-cell;height:10px");
  Element* c = t.node("display:table-cell;width:50px");
  Element* d = t.node("display:table-cell;height:20px");
  Element* table = t.node("display:table;table-layout:fixed;width:96px",
                          t.node("display:table-row", a, b), t.node("display:table-row", c, d));
  Element* root = t.node("", table);
  t.run(root);
  EXPECT_EQ(d->rect, R(24, 0, 72, 20));
  table->style = t.el("display:table;table-layout:auto")->style;
  mark_dirty(table, DirtyLayout);
  t.run(root);
  EXPECT_EQ(a->rect.w(), 50);
  EXPECT_EQ(b->rect.x0, 50);
  EXPECT_EQ(table->rect, R(0, 0, 50, 30));
}

FIXTURE(table_implicit_overspan, 300, 100, 0.01f,
    {-1, 0, 0, "display:table;border-spacing:4px", 0, 0, 28, 18},
    {0, 0, 0, "display:table-row", 4, 4, 20, 10},
    {1, 0, 0, "display:table-cell;-iw-colspan:1000", 0, 0, 20, 10},
    {2, 0, 0, "width:20px;height:10px", 0, 0, 20, 10})

FIXTURE(table_implicit_overspan_boundary, 300, 100, 0.01f,
    {-1, 0, 0, "display:table;border-spacing:4px", 0, 0, 42, 32},
    {0, 0, 0, "display:table-row", 4, 4, 34, 10},
    {1, 0, 0, "display:table-cell;-iw-colspan:1000;height:10px", 0, 0, 34, 10},
    {0, 0, 0, "display:table-row", 4, 18, 34, 10},
    {3, 0, 0, "display:table-cell;width:20px;height:10px", 0, 0, 20, 10},
    {3, 0, 0, "display:table-cell;-iw-colspan:999;width:10px", 24, 0, 10, 10})

TEST(ui_layout_table_colgroup_width) {
  for (int children = 0; children <= 1; children++) {
    TestTree t;
    Element* group = t.node("display:table-column-group;width:30px");
    Attr span{"span", "2"};
    group->set_attrs({&span, 1});
    if (children) {
      append_child(group, t.node("display:table-column"));
      append_child(group, t.node("display:table-column;width:16px"));
    }
    Element* a = t.node("display:table-cell;height:10px");
    Element* b = t.node("display:table-cell");
    Element* c = t.node("display:table-cell");
    Element* table = t.node("display:table;table-layout:fixed;width:100px", group, t.node("display:table-column"),
                            t.node("display:table-row", a, b, c));
    t.run(t.node("", table));
    EXPECT_EQ(a->rect.w(), 30);
    EXPECT_EQ(b->rect.w(), children ? 16 : 30);
    EXPECT_EQ(c->rect.w(), children ? 54 : 40);
    EXPECT_EQ(group->rect, R(0, 0, c->rect.x0, 10));
  }
}

TEST(ui_layout_table_colgroup_perimeter) {
  for (int children = 0; children <= 1; children++) {
    TestTree t;
    Element* group = t.node("display:table-column-group;border-left:6px solid;border-right:4px solid");
    Attr span{"span", "2"};
    Element* right = group;
    if (children) {
      append_child(group, t.node("display:table-column"));
      right = t.node("display:table-column;border-right:4px solid");
      append_child(group, right);
    } else {
      group->set_attrs({&span, 1});
    }
    Element* row = t.node("display:table-row", t.node("display:table-cell;height:10px"), t.node("display:table-cell"));
    Element* table = t.node("display:table;width:100px;border-collapse:collapse;border-left:2px solid", group, row);
    t.run(t.node("", table));
    REQUIRE(table->table_borders());
    EXPECT_EQ(table->table_borders()->segments.len, 2u);
    u32 outer = 0;
    for (const auto& seg : table->table_borders()->segments) {
      if (seg.box.x0 == 0 && seg.edge.owner == group && seg.edge.side == SideLeft && seg.edge.width == 6) outer++;
      if (seg.box.x1 == table->rect.w() && seg.edge.owner == right && seg.edge.side == SideRight && seg.edge.width == 4)
        outer++;
    }
    EXPECT_EQ(outer, 2u);
  }
}

TEST(ui_layout_table_span_and_group_order) {
  TestTree t;
  Element* a = t.node("display:table-cell;width:24px");
  Attr span{"rowspan", "2"};
  a->set_attrs({&span, 1});
  Element* b = t.node("display:table-cell;width:48px;height:12px");
  Element* c = t.node("display:table-cell;height:18px");
  Element* body = t.node("display:table-row-group", t.node("display:table-row", a, b), t.node("display:table-row", c));
  Element* head = t.node("display:table-header-group", t.node("display:table-row", t.node("display:table-cell;height:6px")));
  Element* table = t.node("display:table;border-spacing:2px 3px",body,head);
  t.run(t.node("",table));
  EXPECT_EQ(head->rect, R(2,3,74,6));
  EXPECT_EQ(body->rect, R(2,12,74,33));
  EXPECT_EQ(a->rect, R(0,0,24,33));
  EXPECT_EQ(c->rect, R(26,0,48,18));
}

TEST(ui_layout_table_collapsed_content_width_is_stable) {
  TestTree t;
  Element* table = t.node("display:table;border-collapse:collapse;box-sizing:content-box;width:100px;padding:20px",
                          t.node("display:table-row", t.node("display:table-cell;height:10px")));
  Element* root = t.node("", table);
  t.run(root);
  EXPECT_EQ(table->rect.w(), 100);
  layout_invalidate(root);
  t.run(root);
  EXPECT_EQ(table->rect.w(), 100);
}

TEST(ui_layout_table_collapsed_side_insets_use_first_row) {
  TestTree t;
  Element* first = t.node("display:table-row", t.node("display:table-cell;height:10px;border-left:2px solid;border-right:4px solid"));
  Element* later = t.node("display:table-row", t.node("display:table-cell;height:10px;border-left:10px solid;border-right:12px solid"));
  Element* table = t.node("display:table;border-collapse:collapse;box-sizing:border-box;width:100px", first, later);
  t.run(t.node("", table));
  EXPECT_EQ(first->rect.x0, 1);
  EXPECT_EQ(first->rect.x1, 98);
  REQUIRE(table->table_borders());
  f32 left = 0, right = 0;
  for (const auto& segment : table->table_borders()->segments) {
    left = min(left, segment.box.x0);
    right = max(right, segment.box.x1);
  }
  EXPECT_EQ(left, -4);
  EXPECT_EQ(right, 104);
}

TEST(ui_layout_table_collapse_and_revert) {
  TestTree t;
  Element* child = t.node("height:8px");
  Element* a = t.node("display:table-cell;width:40px;height:24px;border-right:6px solid");
  Element* b = t.node("display:table-cell;border-left:4px solid;vertical-align:bottom",child);
  Element* row = t.node("display:table-row",a,b);
  Element* table = t.node("display:table;table-layout:fixed;width:100px;border-collapse:collapse",row);
  Element* root = t.node("",table);
  t.run(root);
  REQUIRE(table->table_borders());
  REQUIRE_EQ(table->table_borders()->segments.len,1u);
  EXPECT_EQ(table->table_borders()->segments[0].box,R(37,0,6,24));
  EXPECT_EQ(child->rect,R(3,16,57,8));
  table->style = t.el("display:table;table-layout:fixed;width:100px;border-collapse:separate")->style;
  mark_dirty(table,DirtyLayout);
  t.run(root);
  EXPECT_EQ(child->rect,R(4,16,56,8));
}

TEST(ui_layout_table_collapsed_cell_leaves_flow) {
  TestTree t;
  auto* cell = t.node("display:table-cell;width:100px;box-sizing:content-box;border:10px solid");
  const Style* in_flow = cell->style;
  auto* row = t.node("display:table-row", cell);
  auto* table = t.node("display:table;border-collapse:collapse", row);
  t.run(table);
  EXPECT_EQ(cell->rect.w(), 110);
  cell->style = t.el("display:table-cell;width:100px;box-sizing:content-box;border:10px solid;position:absolute")->style;
  mark_dirty(cell, DirtyLayout);
  t.run(table);
  EXPECT_EQ(cell->rect.w(), 120);
  cell->style = in_flow;
  mark_dirty(cell, DirtyLayout);
  t.run(table);
  EXPECT_EQ(cell->rect.w(), 110);
}

TEST(ui_layout_table_collapsed_anonymous_intrinsic_cell) {
  TestTree t;
  auto* cell = t.node("display:table-cell;width:100px;box-sizing:content-box;border:10px solid");
  auto* host = t.node("width:max-content;border-collapse:collapse", t.node("display:contents", cell));
  t.run(host);
  EXPECT_EQ(host->rect.w(), 120);  // grid includes the outer half of each winning side
  EXPECT_EQ(cell->rect.x0, 5);
  EXPECT_EQ(cell->rect.w(), 110);
}

TEST(ui_layout_table_collapsed_flex_item_changes_display) {
  TestTree t;
  auto* cell = t.node("display:table-cell;border:10px solid;height:20px");
  auto* item = t.node("display:table;border-collapse:collapse", cell);
  auto* next = t.node("width:10px");
  auto* flex = t.node("display:flex;width:600px", item, next);
  t.run(flex);
  REQUIRE(item->table_borders());
  item->style = t.el("width:100px;box-sizing:content-box")->style;
  mark_dirty(item, DirtyLayout);
  t.run(flex);
  EXPECT_EQ(item->rect.w(), 100);
  EXPECT_EQ(next->rect.x0, 100);
  REQUIRE(item->table_layout());
  layout_release_tree(flex);
  EXPECT(!item->table_layout());
  iw_test_table_layout_paths = 0;
  layout_release_tree(flex);
  EXPECT_EQ(iw_test_table_layout_paths, 0u);
}

TEST(ui_layout_absolute_and_fixed) {
  TestTree t;
  Element* a = t.node("position:absolute;inset:0;margin:auto;width:100px;height:50px");
  Element* b = t.node("position:absolute;right:10px;bottom:10px;width:20px;height:20px");
  Element* c = t.node("position:fixed;top:0;left:0;right:0;height:5px");
  Element* inner = t.node("margin-left:30px", c);
  Element* box = t.node("position:relative;width:300px;height:200px;margin:40px", a, b, inner);
  t.run(t.node("", box));
  EXPECT_EQ(a->rect, R(100, 75, 100, 50));
  EXPECT_EQ(b->rect, R(270, 170, 20, 20));
  EXPECT_EQ(c->rect, R(-70, -40, 800, 5));  // relative to its parent, placed in the viewport
}

TEST(ui_layout_overflow_scroll) {
  TestTree t;
  Element* big = t.node("width:500px;height:300px");
  Element* sc = t.node("overflow:auto;width:200px;height:100px;padding:10px;border:1px solid", big);
  sc->set_scroll({1000, 50});
  t.run(t.node("", sc));
  // Content end plus the end padding: 10 + 500 + 10 by 10 + 300 + 10.
  EXPECT_EQ(sc->scroll_size(), (V2{520, 320}));
  EXPECT_EQ(sc->scroll(), (V2{322, 50}));  // clamped to 520 - 198
}

static void with_gutter(Element* e, ScrollbarGutter mode) {
  Style* s = arena_new<Style>(scratch());
  *s = *e->style;
  ScrollbarStyle* bars = arena_new<ScrollbarStyle>(scratch());
  bars->gutter = mode;
  s->scrollbar = bars;
  e->style = s;
}

TEST(ui_scrollbar_fix_auto_list_resize) {
  TestTree t;
  Element* list = t.node("height:240px;overflow:auto");
  with_gutter(list, ScrollbarGutter::Auto);
  for (u32 i = 0; i < 1000; ++i) append_child(list, t.node("height:20px"));
  t.run(list, 300, 240);
  t.stats = {};
  layout_invalidate(list);
  t.run(list, 320, 240);
  EXPECT_EQ(t.stats.visits, 1001u);
  EXPECT_EQ(t.stats.runs, 1001u);
  EXPECT_EQ(list->last->rect.w(), 310.f);
  EXPECT_EQ(list->scroll_size().y, 20000.f);

  while (list->child_count > 12) remove_child(list->last);
  layout_invalidate(list);
  t.run(list, 320, 240);
  EXPECT_EQ(list->gutters, 0);
  EXPECT_EQ(list->last->rect.w(), 320.f);
}

TEST(ui_scrollbar_fix_auto_list_width_dependent_tail) {
  // The tail row is 325px wide without the right gutter, but only 305px with it.
  TestTree t;
  Element* fresh = t.node("height:20px;overflow:auto", t.node("height:30px"), t.node("height:10px;width:calc(200% - 315px)"));
  with_gutter(fresh, ScrollbarGutter::Auto);
  // From scratch the gutterless pass overflows on both axes: both gutters, on every layout.
  for (u32 frame = 0; frame < 2; ++frame) {
    layout_invalidate(fresh);
    t.run(fresh, 320, 20);
    EXPECT_EQ(fresh->gutters, GutterRight | GutterBottom);
  }
  // A list that already has the right gutter speculates with it, and the tail fits beside it.
  Element* list = t.node("height:20px;overflow:auto", t.node("height:30px"), t.node("height:10px"));
  with_gutter(list, ScrollbarGutter::Auto);
  t.run(list, 320, 20);
  REQUIRE(list->gutters == GutterRight);
  list->last->style = t.node("height:10px;width:calc(200% - 315px)")->style;
  layout_invalidate(list);
  t.run(list, 320, 20);
  EXPECT_EQ(list->gutters, GutterRight);
  EXPECT_EQ(list->last->rect.w(), 305.f);
  EXPECT_EQ(list->scroll_size().x, 310.f);
}

// An overflow:auto list with an auto gutter and n fixed 20px rows, laid out once at 300x240.
static Element* gutter_list(TestTree& t, u32 n, const char* css = "height:240px;overflow:auto") {
  Element* list = t.node(css);
  with_gutter(list, ScrollbarGutter::Auto);
  for (u32 i = 0; i < n; ++i) append_child(list, t.node("height:20px"));
  return list;
}

// A first layout starts with the right gutter when the fixed rows alone overflow: one pass.
TEST(ui_scrollbar_fix_speculate_first_layout) {
  TestTree t;
  Element* list = gutter_list(t, 1000);
  iw_test_gutter_width_checks = iw_test_gutter_row_inspections = 0;
  u64 allocs = heap_alloc_count();
  t.run(list, 300, 240);
  allocs = heap_alloc_count() - allocs;
  EXPECT_EQ(t.stats.visits, 1001u);
  EXPECT_EQ(iw_test_gutter_width_checks, 1u);
  EXPECT_EQ(iw_test_gutter_row_inspections, 1000u);
  EXPECT_EQ(t.stats.runs, 1001u);
  EXPECT_EQ(list->gutters, GutterRight);
  EXPECT_EQ(list->last->rect, R(0, 19980, 290, 20));
  EXPECT_EQ(list->scroll_size().y, 20000.f);
  EXPECT_EQ(scroll_max(list), (V2{0, 19760}));
  // At most what main's first layout of this list allocates run alone (7); fewer once other tests
  // grew the shared arrays.
  EXPECT(allocs <= 7u);
  // 12 rows fit: no gutter, one pass.
  Element* few = gutter_list(t, 12);
  t.stats = {};
  t.run(few, 300, 240);
  EXPECT_EQ(t.stats.visits, 13u);
  EXPECT_EQ(few->gutters, 0);
  EXPECT_EQ(few->last->rect.w(), 300.f);
}

static void layout_nested_panels(TestTree& t, Element* panels) {
  Element* root = panels;
  for (u32 i = 1; i < 64; ++i) root = t.node("", root);
  iw_test_gutter_width_checks = iw_test_gutter_row_inspections = 0;
  t.run(root, 300, 240);
}

TEST(ui_scrollbar_fix_first_solve_ineligible_ancestor_work) {
  TestTree t;
  Element* panels = t.node("");
  for (u32 i = 0; i < 1000; ++i) {
    Element* panel = t.node("overflow-y:auto");
    with_gutter(panel, ScrollbarGutter::Auto);
    append_child(panels, panel);
  }
  layout_nested_panels(t, panels);
  EXPECT_EQ(iw_test_gutter_width_checks, 0u);
  EXPECT_EQ(iw_test_gutter_row_inspections, 0u);
  for (Element* panel = panels->first; panel; panel = panel->next) {
    EXPECT_EQ(panel->rect, R(0, 0, 300, 0));
    EXPECT_EQ(panel->gutters, 0);
    EXPECT_EQ(scroll_max(panel), V2{});
  }
}

TEST(ui_scrollbar_fix_first_solve_fitting_rows_skip_ancestor_work) {
  const u32 row_counts[] = {1, 34};
  for (u32 rows : row_counts) {
    TestTree t;
    Element* panels = t.node("");
    f32 h = rows == 1 ? 20.f : 340.f;
    for (u32 i = 0; i < 1000; ++i) {
      Element* panel = t.node(rows == 1 ? "height:20px;overflow-y:auto" : "height:340px;overflow-y:auto");
      with_gutter(panel, ScrollbarGutter::Auto);
      for (u32 j = 0; j < rows; ++j) append_child(panel, t.node("height:10px"));
      append_child(panels, panel);
    }
    layout_nested_panels(t, panels);
    EXPECT_EQ(iw_test_gutter_row_inspections, 1000u * rows);
    EXPECT_EQ(t.stats.visits, 64u + 1000u * (1 + rows));
    EXPECTF(iw_test_gutter_width_checks == 0, "%u rows: %u width checks", rows, iw_test_gutter_width_checks);
    f32 y = 0;
    for (Element* panel = panels->first; panel; panel = panel->next) {
      EXPECT_EQ(panel->rect, R(0, y, 300, h));
      f32 ry = 0;
      for (Element* row = panel->first; row; row = row->next, ry += 10)
        EXPECT_EQ(row->rect, R(0, ry, 300, 10));
      EXPECT_EQ(panel->gutters, 0);
      EXPECT_EQ(scroll_max(panel), V2{});
      y += h;
    }
  }
}

static void check_stretched_panels(u32 wrappers, u32 h, const char* outer_css = "", bool with_noop_resized = false) {
  TestTree t;
  u32 resized_calls = 0;
  if (with_noop_resized) t.resized = [&resized_calls](Element*) { resized_calls++; };
  Element* wrapper = t.node(wrappers == 1 ? outer_css : "");
  for (u32 i = 0; i < 1000; ++i) {
    Element* panel = t.node(h == 340 ? "height:340px;overflow-y:auto" : "height:320px;overflow-y:auto");
    with_gutter(panel, ScrollbarGutter::Auto);
    for (u32 j = 0; j < 34; ++j) append_child(panel, t.node("height:10px"));
    append_child(wrapper, panel);
  }
  iw_test_gutter_width_checks = iw_test_gutter_row_inspections = 0;
  Element* outer = wrapper;
  for (u32 i = 1; i < wrappers; ++i) outer = t.node(i + 1 == wrappers ? outer_css : "", outer);
  t.run(t.node("display:flex;flex-direction:column", outer), 300, 240);
  if (with_noop_resized) EXPECT(resized_calls > 1000u);
  EXPECT_EQ(wrapper->rect.w(), 300.f);
  f32 y = 0;
  for (Element* panel = wrapper->first; panel; panel = panel->next) {
    EXPECT_EQ(panel->rect, R(0, y, 300, (f32)h));
    EXPECT_EQ(panel->gutters, h == 340 ? 0 : GutterRight);
    EXPECT_EQ(scroll_max(panel), (V2{0, (f32)(340 - h)}));
    f32 ry = 0;
    for (Element* row = panel->first; row; row = row->next, ry += 10)
      EXPECT_EQ(row->rect, R(0, ry, h == 340 ? 300.f : 290.f, 10));
    y += (f32)h;
  }
  EXPECTF(iw_test_gutter_row_inspections == 0, "%u wrappers (%s), %u px: %u rows, %u width checks, %llu visits",
          wrappers, outer_css, h, iw_test_gutter_row_inspections, iw_test_gutter_width_checks,
          (unsigned long long)t.stats.visits);
  EXPECT_EQ(iw_test_gutter_width_checks, 0u);
  EXPECT_EQ(t.stats.visits, (h == 340 ? 1u : 2u) * (35003u + wrappers));
}

TEST(ui_scrollbar_fix_first_solve_stretched_wrapper_bounds_row_work) {
  check_stretched_panels(1, 340);
  check_stretched_panels(1, 320);
  check_stretched_panels(1, 340, "display:inline");
  check_stretched_panels(1, 320, "display:inline");
  check_stretched_panels(1, 340, "display:inline;width:300px");
}

TEST(ui_scrollbar_fix_first_solve_deep_stretched_fit) {
  check_stretched_panels(66, 340);
}

TEST(ui_scrollbar_fix_first_solve_deep_contents_single_fitting_row) {
  const char* outer_styles[] = {"", "display:inline"};
  for (const char* outer_css : outer_styles) {
    TestTree t;
    Element* panel = t.node("height:340px;overflow-y:auto", t.node("height:10px"));
    with_gutter(panel, ScrollbarGutter::Auto);
    Element* item = t.node(outer_css, panel);
    Element* chain = item;
    for (u32 i = 0; i < 128; ++i) chain = t.node("display:contents", chain);
    iw_test_gutter_width_checks = iw_test_gutter_row_inspections = 0;
    t.run(t.node("display:flex;flex-direction:column", chain), 300, 240);
    EXPECT_EQ(iw_test_gutter_width_checks, 0u);
    EXPECT_EQ(iw_test_gutter_row_inspections, 0u);
    EXPECT_EQ(panel->rect, R(0, 0, 300, 340));
    EXPECT_EQ(panel->first->rect, R(0, 0, 300, 10));
    EXPECT_EQ(panel->gutters, 0);
    EXPECT_EQ(scroll_max(panel), V2{});
  }
}

TEST(ui_scrollbar_fix_first_solve_resized_callback_invalidates_width_proof) {
  // 1. A read-only / no-op resized observer must not defeat O(1) forced-width rejection.
  check_stretched_panels(66, 340, "", true);

  // 2. Mutating a cached WpFail ancestor (position:sticky -> position:relative) invalidates
  //    GutterWidthProof entries for subsequent siblings under four mutation paths:
  //    mode 0: in-place style mutation + layout_style_updated(block)
  //    mode 1: direct block->style pointer swap (without layout_style_updated)
  //    mode 2: multi-level direct block->style pointer swap through an unchanged auto wrapper
  //    mode 3: in-place style mutation + mark_dirty(block, DirtyLayout)
  for (u32 mode = 0; mode < 4; ++mode) {
    TestTree t;
    auto make_panel = [&] {
      Element* p = t.node("height:320px;overflow-y:auto");
      with_gutter(p, ScrollbarGutter::Auto);
      for (u32 j = 0; j < 34; ++j) append_child(p, t.node("height:10px"));
      return p;
    };
    Element* panel1 = make_panel();
    Element* panel2 = make_panel();
    Element* container = mode == 2 ? t.node("", panel1, panel2) : nullptr;
    Element* block = mode == 2 ? t.node("width:300px;position:sticky", container)
                               : t.node("width:300px;position:sticky", panel1, panel2);
    Style* mutable_style = arena_new<Style>(scratch(), *block->style);
    block->style = mutable_style;
    const Style* relative_style = t.el("width:300px;position:relative")->style;
    struct ResizedState {
      Element* panel1;
      Element* block;
      Style* mutable_style;
      const Style* relative_style;
      u32 mode;
      bool flipped = false;
    } rs{panel1, block, mutable_style, relative_style, mode};
    t.resized = [&rs](Element* el) {
      if (el == rs.panel1 && !rs.flipped) {
        rs.flipped = true;
        if (rs.mode == 0) {
          rs.mutable_style->layout.position = Position::Relative;
          layout_style_updated(rs.block);
        } else if (rs.mode == 3) {
          rs.mutable_style->layout.position = Position::Relative;
          mark_dirty(rs.block, DirtyLayout);
        } else {
          rs.block->style = rs.relative_style;
        }
      }
    };
    iw_test_layout_row_parent = panel2;
    iw_test_layout_row_visits = 0;
    t.run(t.node("", block), 300, 240);
    iw_test_layout_row_parent = nullptr;
    EXPECT(rs.flipped);
    // Panel 1 fails proof (sticky) and solves in 2 passes; after its resized callback flips the
    // ancestor to relative, panel 2 must not hit stale WpFail and seeds directly at 290px (34 rows).
    EXPECTF(iw_test_layout_row_visits == 34u, "sticky->relative mode %u: %u panel2 row visits", mode,
            iw_test_layout_row_visits);
    EXPECT_EQ(panel1->gutters, GutterRight);
    EXPECT_EQ(panel2->gutters, GutterRight);
    EXPECT_EQ(panel1->last->rect, R(0, 330, 290, 10));
    EXPECT_EQ(panel2->last->rect, R(0, 330, 290, 10));
    EXPECT_EQ(scroll_max(panel1), (V2{0, 20}));
    EXPECT_EQ(scroll_max(panel2), (V2{0, 20}));
  }

  // 3. Mutating an intermediate auto-width block below an active stretched flex item to
  //    width:300px must invalidate O(1) rejection under all mutation paths:
  //    mode 0: in-place mutation + layout_style_updated(mid) (assigned_width gen mismatch)
  //    mode 1: direct mid->style pointer swap on immediate parent
  //    mode 2: direct mid->style pointer swap above an unchanged inner auto wrapper
  for (u32 mode = 0; mode < 3; ++mode) {
    TestTree t;
    auto make_panel = [&] {
      Element* p = t.node("height:320px;overflow-y:auto");
      with_gutter(p, ScrollbarGutter::Auto);
      for (u32 j = 0; j < 34; ++j) append_child(p, t.node("height:10px"));
      return p;
    };
    Element* panel1 = make_panel();
    Element* panel2 = make_panel();
    Element* inner = mode == 2 ? t.node("", panel1, panel2) : nullptr;
    Element* mid = mode == 2 ? t.node("", inner) : t.node("", panel1, panel2);
    Style* mid_style = arena_new<Style>(scratch(), *mid->style);
    mid->style = mid_style;
    const Style* fixed_style = t.el("width:300px")->style;
    Element* outer = t.node("", mid);
    struct ResizedState {
      Element* panel1;
      Element* mid;
      Style* mid_style;
      const Style* fixed_style;
      u32 mode;
      bool flipped = false;
    } rs{panel1, mid, mid_style, fixed_style, mode};
    t.resized = [&rs](Element* el) {
      if (el == rs.panel1 && !rs.flipped) {
        rs.flipped = true;
        if (rs.mode == 0) {
          rs.mid_style->layout.width = len_px(300);
          layout_style_updated(rs.mid);
        } else {
          rs.mid->style = rs.fixed_style;
        }
      }
    };
    iw_test_layout_row_parent = panel2;
    iw_test_layout_row_visits = 0;
    t.run(t.node("display:flex;flex-direction:column", outer), 300, 240);
    iw_test_layout_row_parent = nullptr;
    EXPECT(rs.flipped);
    EXPECTF(iw_test_layout_row_visits == 34u, "assigned_width mode %u: %u panel2 row visits", mode,
            iw_test_layout_row_visits);
    EXPECT_EQ(panel1->gutters, GutterRight);
    EXPECT_EQ(panel2->gutters, GutterRight);
    EXPECT_EQ(panel1->last->rect, R(0, 330, 290, 10));
    EXPECT_EQ(panel2->last->rect, R(0, 330, 290, 10));
    EXPECT_EQ(scroll_max(panel1), (V2{0, 20}));
    EXPECT_EQ(scroll_max(panel2), (V2{0, 20}));
  }

  // 4. After a mid-layout invalidation inside a deep stretched flex scope mismatches
  //    assigned_width.gen, one overflowing sibling re-establishes a current-gen WpFail on
  //    e->parent so all remaining fitting direct siblings reject with 0 row inspections.
  {
    TestTree t;
    auto make_panel = [&](u32 h) {
      Element* p = t.node(h == 340 ? "height:340px;overflow-y:auto" : "height:320px;overflow-y:auto");
      with_gutter(p, ScrollbarGutter::Auto);
      for (u32 j = 0; j < 34; ++j) append_child(p, t.node("height:10px"));
      return p;
    };
    Element* wrapper = t.node("");
    Element* panel0 = make_panel(320);
    Element* panel1 = make_panel(320);
    append_child(wrapper, panel0);
    append_child(wrapper, panel1);
    for (u32 i = 0; i < 1000; ++i) append_child(wrapper, make_panel(340));
    Element* outer = wrapper;
    for (u32 i = 1; i < 66; ++i) outer = t.node("", outer);
    Element* unrelated = t.node("");
    struct InvalState {
      Element* panel0;
      Element* unrelated;
      bool fired = false;
    } is{panel0, unrelated};
    t.resized = [&is](Element* el) {
      if (el == is.panel0 && !is.fired) {
        is.fired = true;
        layout_style_updated(is.unrelated);
      }
    };
    iw_test_gutter_width_checks = iw_test_gutter_row_inspections = 0;
    t.run(t.node("display:flex;flex-direction:column", outer, unrelated), 300, 240);
    EXPECT(is.fired);
    // panel0 rejected via assigned_width (0 checks, 0 rows); panel1 proved WpFail on wrapper
    // (67 checks, 34 rows); all 1,000 fitting siblings hit WpFail on e->parent (0 checks, 0 rows).
    EXPECTF(iw_test_gutter_row_inspections == 34u, "post-invalidation row inspections: %u",
            iw_test_gutter_row_inspections);
    EXPECTF(iw_test_gutter_width_checks <= 67u, "post-invalidation width checks: %u", iw_test_gutter_width_checks);
    EXPECT_EQ(panel0->gutters, GutterRight);
    EXPECT_EQ(panel1->gutters, GutterRight);
    EXPECT_EQ(panel0->last->rect, R(0, 330, 290, 10));
    EXPECT_EQ(panel1->last->rect, R(0, 330, 290, 10));
    u32 fit_count = 0;
    for (Element* p = panel1->next; p; p = p->next, ++fit_count) {
      EXPECT_EQ(p->gutters, 0);
      EXPECT_EQ(scroll_max(p), V2{});
      EXPECT_EQ(p->last->rect, R(0, 330, 300, 10));
    }
    EXPECT_EQ(fit_count, 1000u);
  }

  // 5. Swapping an intermediate display:contents wrapper between two AssignedWidthScope frames
  //    (flex -> outer -> contents -> inner -> [panel1, panel2]) to display:block;width:300px
  //    must invalidate the cached assigned-width rejection.
  {
    TestTree t;
    auto make_panel = [&] {
      Element* p = t.node("height:320px;overflow-y:auto");
      with_gutter(p, ScrollbarGutter::Auto);
      for (u32 j = 0; j < 34; ++j) append_child(p, t.node("height:10px"));
      return p;
    };
    Element* panel1 = make_panel();
    Element* panel2 = make_panel();
    Element* inner = t.node("", panel1, panel2);
    Element* contents = t.node("display:contents", inner);
    Element* outer = t.node("", contents);
    const Style* fixed_block = t.el("display:block;width:300px")->style;
    struct SwapState {
      Element* panel1;
      Element* target;
      const Style* next_style;
      bool flipped = false;
    } ss{panel1, contents, fixed_block};
    t.resized = [&ss](Element* el) {
      if (el == ss.panel1 && !ss.flipped) {
        ss.flipped = true;
        ss.target->style = ss.next_style;
      }
    };
    iw_test_layout_row_parent = panel2;
    iw_test_layout_row_visits = 0;
    t.run(t.node("display:flex;flex-direction:column", outer), 300, 240);
    iw_test_layout_row_parent = nullptr;
    EXPECT(ss.flipped);
    EXPECTF(iw_test_layout_row_visits == 34u, "contents->block between scopes: %u panel2 row visits", iw_test_layout_row_visits);
    EXPECT_EQ(panel1->gutters, GutterRight);
    EXPECT_EQ(panel2->gutters, GutterRight);
    EXPECT_EQ(panel1->last->rect, R(0, 330, 290, 10));
    EXPECT_EQ(panel2->last->rect, R(0, 330, 290, 10));
    EXPECT_EQ(scroll_max(panel1), (V2{0, 20}));
    EXPECT_EQ(scroll_max(panel2), (V2{0, 20}));
  }

  // 6. Swapping the root AssignedWidthScope's rejecting box_parent (flex -> outer -> [panel1,
  //    panel2]) from flex to display:block;width:300px must invalidate the active scope.
  {
    TestTree t;
    auto make_panel = [&] {
      Element* p = t.node("height:320px;overflow-y:auto");
      with_gutter(p, ScrollbarGutter::Auto);
      for (u32 j = 0; j < 34; ++j) append_child(p, t.node("height:10px"));
      return p;
    };
    Element* panel1 = make_panel();
    Element* panel2 = make_panel();
    Element* outer = t.node("", panel1, panel2);
    Element* flex = t.node("display:flex;flex-direction:column", outer);
    const Style* fixed_block = t.el("display:block;width:300px")->style;
    struct SwapState {
      Element* panel1;
      Element* target;
      const Style* next_style;
      bool flipped = false;
    } ss{panel1, flex, fixed_block};
    t.resized = [&ss](Element* el) {
      if (el == ss.panel1 && !ss.flipped) {
        ss.flipped = true;
        ss.target->style = ss.next_style;
      }
    };
    iw_test_layout_row_parent = panel2;
    iw_test_layout_row_visits = 0;
    t.run(flex, 300, 240);
    iw_test_layout_row_parent = nullptr;
    EXPECT(ss.flipped);
    EXPECTF(iw_test_layout_row_visits == 34u, "flex->block same scope: %u panel2 row visits", iw_test_layout_row_visits);
    EXPECT_EQ(panel1->gutters, GutterRight);
    EXPECT_EQ(panel2->gutters, GutterRight);
    EXPECT_EQ(panel1->last->rect, R(0, 330, 290, 10));
    EXPECT_EQ(panel2->last->rect, R(0, 330, 290, 10));
    EXPECT_EQ(scroll_max(panel1), (V2{0, 20}));
    EXPECT_EQ(scroll_max(panel2), (V2{0, 20}));
  }

  // 7. Swapping flex to display:block;width:300px before a sibling stretched item enters a new
  //    AssignedWidthScope (flex -> [outer1 -> panel1, outer2 -> panel2]) must not let the new
  //    scope short-circuit validation via verified_seq.
  {
    TestTree t;
    auto make_panel = [&] {
      Element* p = t.node("height:320px;overflow-y:auto");
      with_gutter(p, ScrollbarGutter::Auto);
      for (u32 j = 0; j < 34; ++j) append_child(p, t.node("height:10px"));
      return p;
    };
    Element* panel1 = make_panel();
    Element* panel2 = make_panel();
    Element* outer1 = t.node("", panel1);
    Element* outer2 = t.node("", panel2);
    Element* flex = t.node("display:flex;flex-direction:column", outer1, outer2);
    const Style* fixed_block = t.el("display:block;width:300px")->style;
    struct SwapState {
      Element* panel1;
      Element* target;
      const Style* next_style;
      bool flipped = false;
    } ss{panel1, flex, fixed_block};
    t.resized = [&ss](Element* el) {
      if (el == ss.panel1 && !ss.flipped) {
        ss.flipped = true;
        ss.target->style = ss.next_style;
      }
    };
    iw_test_layout_row_parent = panel2;
    iw_test_layout_row_visits = 0;
    t.run(flex, 300, 240);
    iw_test_layout_row_parent = nullptr;
    EXPECT(ss.flipped);
    EXPECTF(iw_test_layout_row_visits == 34u, "flex->block new sibling scope: %u panel2 row visits", iw_test_layout_row_visits);
    EXPECT_EQ(panel1->gutters, GutterRight);
    EXPECT_EQ(panel2->gutters, GutterRight);
    EXPECT_EQ(panel1->last->rect, R(0, 330, 290, 10));
    EXPECT_EQ(panel2->last->rect, R(0, 330, 290, 10));
    EXPECT_EQ(scroll_max(panel1), (V2{0, 20}));
    EXPECT_EQ(scroll_max(panel2), (V2{0, 20}));
  }

  // 8. A cached WpFrontier with next_def == true (e.flags & 2u) must not revalidate after e.next
  //    changes from display:contents to display:block;width:auto
  //    (flex -> e2 (display:contents) -> e1 (width:300px) -> [panel1 (3-row frontier seed), panel2]).
  {
    TestTree t;
    Element* panel1 = t.node("height:20px;overflow-y:auto");
    with_gutter(panel1, ScrollbarGutter::Auto);
    append_child(panel1, t.node("height:30px"));
    append_child(panel1, t.node("height:10px"));
    append_child(panel1, t.node("height:10px;width:10px"));

    Element* panel2 = t.node("height:320px;overflow-y:auto");
    with_gutter(panel2, ScrollbarGutter::Auto);
    for (u32 j = 0; j < 34; ++j) append_child(panel2, t.node("height:10px"));

    Element* e1 = t.node("width:300px", panel1, panel2);
    Element* e2 = t.node("display:contents", e1);
    Element* flex = t.node("display:flex;flex-direction:column", e2);
    const Style* auto_block = t.el("display:block;width:auto")->style;
    struct SwapState {
      Element* panel1;
      Element* target;
      const Style* next_style;
      bool flipped = false;
    } ss{panel1, e2, auto_block};
    t.resized = [&ss](Element* el) {
      if (el == ss.panel1 && !ss.flipped) {
        ss.flipped = true;
        ss.target->style = ss.next_style;
      }
    };
    iw_test_layout_row_parent = panel2;
    iw_test_layout_row_visits = 0;
    t.run(flex, 300, 240);
    iw_test_layout_row_parent = nullptr;
    EXPECT(ss.flipped);
    EXPECTF(iw_test_layout_row_visits == 34u, "WpFrontier next_def contents->block: %u panel2 row visits",
            iw_test_layout_row_visits);
    EXPECT_EQ(panel1->gutters, GutterRight);
    EXPECT_EQ(panel2->gutters, GutterRight);
    EXPECT_EQ(panel2->last->rect, R(0, 330, 290, 10));
    EXPECT_EQ(scroll_max(panel2), (V2{0, 20}));
  }
}

TEST(ui_scrollbar_fix_first_solve_reentrant_layout_from_resized) {
  auto make_panel = [](TestTree& t, u32 h) {
    Element* p = t.node(h == 340 ? "height:340px;overflow-y:auto" : "height:320px;overflow-y:auto");
    with_gutter(p, ScrollbarGutter::Auto);
    for (u32 j = 0; j < 34; ++j) append_child(p, t.node("height:10px"));
    return p;
  };
  auto build_inner = [&](TestTree& t) {
    Element* fit_inner = t.node("", make_panel(t, 320), make_panel(t, 340));
    Element* fit_wrap = fit_inner;
    for (u32 i = 0; i < 6; ++i) fit_wrap = t.node("", fit_wrap);
    Element* fit_box = t.node("width:fit-content;min-width:200px", fit_wrap);

    Element* flex_inner = t.node("", make_panel(t, 320), make_panel(t, 340));
    Element* flex_wrap = flex_inner;
    for (u32 i = 0; i < 6; ++i) flex_wrap = t.node("", flex_wrap);
    Element* flex_box = t.node("display:flex;flex-direction:column", flex_wrap);

    Element* badge = t.node("position:absolute;left:4px;top:4px;width:24px;height:12px");
    Element* copy = t.node("", t.text("", "popup content"));
    return t.node("position:relative", badge, fit_box, flex_box, copy);
  };
  struct OuterHandles {
    Element* root = nullptr;
    Element* trigger = nullptr;
  };
  auto build_outer = [&](TestTree& t) {
    Element* pass_inner = t.node("", make_panel(t, 320), make_panel(t, 340));
    Element* pass_wrap = pass_inner;
    for (u32 i = 0; i < 8; ++i) pass_wrap = t.node("", pass_wrap);

    Element* max_inner = t.node("", make_panel(t, 320), make_panel(t, 340));
    Element* max_wrap = max_inner;
    for (u32 i = 0; i < 6; ++i) max_wrap = t.node("", max_wrap);
    Element* max_box = t.node("width:max-content;min-width:300px", max_wrap);

    Element* trigger = make_panel(t, 320);
    Element* after_over = make_panel(t, 320);
    Element* after_fit = make_panel(t, 340);
    Element* after_text = t.node("", t.text("", "outer trailing text"));
    Element* flex_inner = t.node("", trigger, after_over, after_fit, after_text);
    Element* flex_wrap = flex_inner;
    for (u32 i = 0; i < 8; ++i) flex_wrap = t.node("", flex_wrap);
    Element* flex_box = t.node("display:flex;flex-direction:column", flex_wrap);

    Element* oof = t.node("position:absolute;right:8px;top:8px;width:40px;height:20px");
    Element* root = t.node("position:relative", oof, pass_wrap, max_box, flex_box);
    return OuterHandles{root, trigger};
  };
  auto expect_trees_equal = [](const TestTree& a, const TestTree& b, const char* label) {
    EXPECT_EQ(a.all.len, b.all.len);
    for (u32 i = 0; i < a.all.len; ++i) {
      EXPECTF(a.all[i]->rect == b.all[i]->rect, "%s element %u rect mismatch", label, i);
      EXPECTF(a.all[i]->gutters == b.all[i]->gutters, "%s element %u gutters mismatch: %u vs %u", label, i, a.all[i]->gutters,
              b.all[i]->gutters);
      EXPECTF(scroll_max(a.all[i]) == scroll_max(b.all[i]), "%s element %u scroll_max mismatch", label, i);
    }
  };

  // 1. Reentrant layout of a second document from resized matches standalone control runs.
  {
    TestTree outer_ctrl;
    OuterHandles ctrl_h = build_outer(outer_ctrl);
    outer_ctrl.run(ctrl_h.root, 300, 240);

    TestTree inner_ctrl;
    Element* inner_ctrl_root = build_inner(inner_ctrl);
    inner_ctrl.run(inner_ctrl_root, 220, 180);

    TestTree outer;
    OuterHandles h = build_outer(outer);
    TestTree inner;
    Element* inner_root = build_inner(inner);
    struct OuterCb {
      TestTree* inner;
      Element* inner_root;
      Element* trigger;
      u32 inner_runs;
    } cb1{&inner, inner_root, h.trigger, 0};
    outer.resized = [&cb1](Element* el) {
      if (el == cb1.trigger && cb1.inner_runs == 0) {
        cb1.inner_runs++;
        cb1.inner->run(cb1.inner_root, 220, 180);
      }
    };
    outer.run(h.root, 300, 240);
    EXPECT_EQ(cb1.inner_runs, 1u);
    expect_trees_equal(outer, outer_ctrl, "outer");
    expect_trees_equal(inner, inner_ctrl, "inner");
    EXPECT_EQ(outer.stats.visits, outer_ctrl.stats.visits);
    EXPECT_EQ(inner.stats.visits, inner_ctrl.stats.visits);
  }

  // 2. Two-level reentrant layout plus raw ancestor style swap must not alias proofs or resized_seq.
  {
    TestTree inner_ctrl;
    Element* inner_ctrl_root = build_inner(inner_ctrl);
    inner_ctrl.run(inner_ctrl_root, 220, 180);

    TestTree leaf_ctrl;
    Element* leaf_ctrl_root = build_inner(leaf_ctrl);
    leaf_ctrl.run(leaf_ctrl_root, 210, 160);

    TestTree outer;
    Element* panel1 = make_panel(outer, 320);
    Element* panel2 = make_panel(outer, 320);
    Element* block = outer.node("width:300px;position:sticky", panel1, panel2);
    const Style* relative_style = outer.el("width:300px;position:relative")->style;

    TestTree inner;
    Element* inner_root = build_inner(inner);
    TestTree leaf;
    Element* leaf_root = build_inner(leaf);
    struct NestedCb {
      TestTree* inner;
      Element* inner_root;
      TestTree* leaf;
      Element* leaf_root;
      Element* panel1;
      Element* block;
      const Style* relative_style;
      bool flipped;
      u32 leaf_runs;
    } cb2{&inner, inner_root, &leaf, leaf_root, panel1, block, relative_style, false, 0};
    inner.resized = [&cb2](Element*) {
      if (cb2.leaf_runs == 0) {
        cb2.leaf_runs++;
        cb2.leaf->run(cb2.leaf_root, 210, 160);
      }
    };
    outer.resized = [&cb2](Element* el) {
      if (el == cb2.panel1 && !cb2.flipped) {
        cb2.flipped = true;
        cb2.inner->run(cb2.inner_root, 220, 180);
        cb2.block->style = cb2.relative_style;
      }
    };
    iw_test_layout_row_parent = panel2;
    iw_test_layout_row_visits = 0;
    outer.run(outer.node("", block), 300, 240);
    iw_test_layout_row_parent = nullptr;

    EXPECT(cb2.flipped);
    EXPECT_EQ(cb2.leaf_runs, 1u);
    EXPECTF(iw_test_layout_row_visits == 34u, "reentrant sticky->relative: %u panel2 row visits", iw_test_layout_row_visits);
    EXPECT_EQ(panel1->gutters, GutterRight);
    EXPECT_EQ(panel2->gutters, GutterRight);
    EXPECT_EQ(panel1->last->rect, R(0, 330, 290, 10));
    EXPECT_EQ(panel2->last->rect, R(0, 330, 290, 10));
    EXPECT_EQ(scroll_max(panel1), (V2{0, 20}));
    EXPECT_EQ(scroll_max(panel2), (V2{0, 20}));
    expect_trees_equal(inner, inner_ctrl, "nested-inner");
    expect_trees_equal(leaf, leaf_ctrl, "nested-leaf");
  }
}

TEST(ui_scrollbar_fix_reentrant_layout_for_queries_cycle_detection) {
  struct OscDoc {
    TestTree tree;
    Element* root = nullptr;
    Element* container = nullptr;
    Element* child = nullptr;
    const Style* w100 = nullptr;
    const Style* w40 = nullptr;

    void init() {
      child = tree.node("width:100px;height:10px");
      w100 = child->style;
      w40 = tree.node("width:40px;height:10px")->style;
      container = tree.node("display:inline-block", child);
      container->style_track.flags |= StyleFlagContainer | StyleFlagSubtreeMedia;
      root = tree.node("", container);
    }

    void retrigger() {
      const Style* start = detail::layout_query_width(container) >= 80.f ? w40 : w100;
      child->style = start;
      layout_style_updated(child);
      mark_dirty(child, DirtyLayout);
    }

    u32 solve(f32 vw = 300, f32 vh = 200, u32 max_rounds = 24) {
      ArenaScope query_scope(scratch());
      Document doc;
      doc.root = root;
      doc.viewport = {vw, vh};
      LayoutContext ctx;
      ctx.measure_text = mock_measure;
      ctx.resized = tree.resized;
      ctx.stats = &tree.stats;
      u32 rounds = 0;
      for (bool first = true; rounds < max_rounds; first = false) {
        auto changes = detail::layout_for_queries(&doc, ctx, first);
        rounds++;
        if (!changes.len) break;
        const Style* next = detail::layout_query_width(container) >= 80.f ? w40 : w100;
        if (child->style != next) {
          child->style = next;
          layout_style_updated(child);
          mark_dirty(child, DirtyLayout);
        }
      }
      return rounds;
    }
  };

  struct DriftDoc {
    TestTree tree;
    Element* root = nullptr;
    Element* container = nullptr;
    Element* child = nullptr;
    Style steps[24];
    u32 step = 0;

    void init() {
      for (u32 i = 0; i < 24; ++i) {
        steps[i].layout.width = len_px(50.f + (f32)i * 10.f);
        steps[i].layout.height = len_px(10.f);
      }
      child = tree.node("");
      child->style = &steps[0];
      container = tree.node("display:inline-block", child);
      container->style_track.flags |= StyleFlagContainer | StyleFlagSubtreeMedia;
      root = tree.node("", container);
    }

    u32 solve(f32 vw = 400, f32 vh = 200, u32 max_rounds = 24) {
      ArenaScope query_scope(scratch());
      Document doc;
      doc.root = root;
      doc.viewport = {vw, vh};
      LayoutContext ctx;
      ctx.measure_text = mock_measure;
      ctx.resized = tree.resized;
      ctx.stats = &tree.stats;
      u32 rounds = 0;
      for (bool first = true; rounds < max_rounds; first = false) {
        auto changes = detail::layout_for_queries(&doc, ctx, first);
        rounds++;
        if (!changes.len) break;
        if (step + 1 < 24) {
          step++;
          child->style = &steps[step];
          layout_style_updated(child);
          mark_dirty(child, DirtyLayout);
        }
      }
      return rounds;
    }
  };

  // Control: standalone oscillating cycle terminates in 3 rounds (100 -> 40 -> 100 repeats).
  OscDoc osc_ctrl;
  osc_ctrl.init();
  u32 osc_ctrl_rounds = osc_ctrl.solve();
  EXPECT_EQ(osc_ctrl_rounds, 3u);
  EXPECT_EQ(osc_ctrl.container->rect, R(0, 0, 100, 10));
  EXPECT_EQ(detail::layout_query_width(osc_ctrl.container), 100.f);

  // Control: standalone monotonically drifting cycle stops at kQueryVisits (8) + 1 = 9 rounds.
  DriftDoc drift_ctrl;
  drift_ctrl.init();
  u32 drift_ctrl_rounds = drift_ctrl.solve();
  EXPECT_EQ(drift_ctrl_rounds, 9u);
  EXPECT_EQ(drift_ctrl.container->rect, R(0, 0, 130, 10));
  EXPECT_EQ(detail::layout_query_width(drift_ctrl.container), 130.f);

  // Case 1: outer oscillating doc1 triggers a multi-round oscillating doc2 inside resized().
  // Both doc1 and doc2 must keep distinct solve IDs so neither resets the other's visit history.
  {
    OscDoc outer, inner;
    outer.init();
    inner.init();
    u32 inner_calls = 0;
    u32 inner_max_rounds = 0;
    outer.tree.resized = [&](Element* el) {
      if (el != outer.container) return;
      inner_calls++;
      if (inner_calls > 1) inner.retrigger();
      u32 r = inner.solve();
      if (r > inner_max_rounds) inner_max_rounds = r;
    };
    u32 outer_rounds = outer.solve();
    EXPECTF(outer_rounds == osc_ctrl_rounds, "reentrant osc outer took %u rounds (expected %u)", outer_rounds, osc_ctrl_rounds);
    EXPECT_EQ(inner_calls, 3u);
    EXPECT_EQ(inner_max_rounds, osc_ctrl_rounds);
    EXPECT_EQ(outer.container->rect, osc_ctrl.container->rect);
    EXPECT_EQ(detail::layout_query_width(outer.container), detail::layout_query_width(osc_ctrl.container));
    EXPECT_EQ(inner.container->rect, osc_ctrl.container->rect);
    EXPECT_EQ(detail::layout_query_width(inner.container), detail::layout_query_width(osc_ctrl.container));
    EXPECT_EQ(outer.tree.stats.caches, osc_ctrl.tree.stats.caches);
    EXPECT_EQ(inner.tree.stats.caches, osc_ctrl.tree.stats.caches);
  }

  // Case 2: outer drifting doc1 triggers inner oscillating doc2 inside resized().
  // Without query_solve isolation, doc1's q.visited resets every round and blows past kQueryVisits.
  {
    DriftDoc outer;
    OscDoc inner;
    outer.init();
    inner.init();
    u32 inner_calls = 0;
    outer.tree.resized = [&](Element* el) {
      if (el != outer.container) return;
      inner_calls++;
      if (inner_calls > 1) inner.retrigger();
      EXPECT_EQ(inner.solve(), osc_ctrl_rounds);
    };
    u32 outer_rounds = outer.solve();
    EXPECTF(outer_rounds == drift_ctrl_rounds, "reentrant drift outer took %u rounds (expected %u)", outer_rounds,
            drift_ctrl_rounds);
    EXPECT_EQ(inner_calls, drift_ctrl_rounds);
    EXPECT_EQ(outer.container->rect, drift_ctrl.container->rect);
    EXPECT_EQ(detail::layout_query_width(outer.container), detail::layout_query_width(drift_ctrl.container));
  }

  // Case 3: interleaved doc2 solve between doc1's new_solve=true and new_solve=false rounds.
  {
    OscDoc doc1, doc2;
    doc1.init();
    doc2.init();
    ArenaScope query_scope(scratch());
    Document d1;
    d1.root = doc1.root;
    d1.viewport = {300, 200};
    LayoutContext ctx1;
    ctx1.measure_text = mock_measure;
    ctx1.stats = &doc1.tree.stats;
    u32 rounds = 0;
    for (bool first = true; rounds < 24; first = false) {
      auto changes = detail::layout_for_queries(&d1, ctx1, first);
      rounds++;
      if (!changes.len) break;
      const Style* next = detail::layout_query_width(doc1.container) >= 80.f ? doc1.w40 : doc1.w100;
      doc1.child->style = next;
      layout_style_updated(doc1.child);
      mark_dirty(doc1.child, DirtyLayout);
      // Interleave a complete multi-round solve of doc2 between doc1 rounds.
      if (rounds > 1) doc2.retrigger();
      EXPECT_EQ(doc2.solve(), osc_ctrl_rounds);
    }
    EXPECTF(rounds == osc_ctrl_rounds, "interleaved doc1 took %u rounds (expected %u)", rounds, osc_ctrl_rounds);
    EXPECT_EQ(doc1.container->rect, osc_ctrl.container->rect);
    EXPECT_EQ(detail::layout_query_width(doc1.container), detail::layout_query_width(osc_ctrl.container));
  }
}

TEST(ui_scrollbar_fix_equivalent_width_reuses_clean_rows) {
  TestTree t;
  Element* block = t.node("");
  for (u32 i = 0; i < 1000; ++i) append_child(block, t.node("height:10px"));
  Element* wrapper = t.node("", block);
  Element* root = t.node("display:flex;flex-direction:column", wrapper);
  auto check_rects = [&] {
    EXPECT_EQ(root->rect, R(0, 0, 300, 10000));
    EXPECT_EQ(wrapper->rect, root->rect);
    EXPECT_EQ(block->rect, root->rect);
    f32 y = 0;
    for (Element* row = block->first; row; row = row->next, y += 10)
      EXPECT_EQ(row->rect, R(0, y, 300, 10));
  };
  t.run(root, 300, 240);
  check_rects();
  auto check_transition = [&](Str style) {
    wrapper->style = t.el(style)->style;
    mark_dirty(wrapper, DirtyLayout);
    t.stats = {};
    iw_test_layout_row_parent = block;
    iw_test_layout_row_visits = 0;
    t.run(root, 300, 240);
    iw_test_layout_row_parent = nullptr;
    check_rects();
    EXPECTF(iw_test_layout_row_visits == 0, "%.*s: %u clean row visits out of %llu visits", (int)style.len(),
            style.ptr, iw_test_layout_row_visits, (unsigned long long)t.stats.visits);
    EXPECT_EQ(t.stats.visits, 5u);
  };
  check_transition("width:300px");
  check_transition("");
}

TEST(ui_scrollbar_fix_first_solve_assigned_width_through_auto_blocks) {
  for (u32 fixed = 0; fixed < 2; ++fixed) {
    TestTree t;
    Element* panel = gutter_list(t, 34, "height:680px;overflow:auto");
    Element* mid = t.node(fixed ? "width:300px" : "", panel);
    Element* stretch = t.node("", mid);
    iw_test_gutter_width_checks = iw_test_gutter_row_inspections = 0;
    t.run(t.node("display:flex;flex-direction:column", stretch), 300, 240);
    EXPECT_EQ(iw_test_gutter_width_checks, 0u);
    EXPECT_EQ(iw_test_gutter_row_inspections, fixed ? 34u : 0u);
    EXPECT_EQ(panel->last->rect, R(0, 660, 300, 20));
    EXPECT_EQ(panel->gutters, 0);
    EXPECT_EQ(scroll_max(panel), V2{});
  }
}

TEST(ui_scrollbar_fix_first_solve_shared_chain_edge_cases) {
  // 1. Mixed fit/overflow auto siblings plus explicit-width siblings under 66 stretched wrappers.
  {
    TestTree t;
    Element* inner = t.node("");
    for (u32 i = 0; i < 100; ++i) {
      bool fit = (i % 2) == 0;
      Element* p = t.node(fit ? "height:340px;overflow-y:auto" : "height:320px;overflow-y:auto");
      with_gutter(p, ScrollbarGutter::Auto);
      for (u32 j = 0; j < 34; ++j) append_child(p, t.node("height:10px"));
      append_child(inner, p);
    }
    for (u32 i = 0; i < 10; ++i) {
      Element* p = t.node("width:300px;height:320px;overflow-y:auto");
      with_gutter(p, ScrollbarGutter::Auto);
      for (u32 j = 0; j < 34; ++j) append_child(p, t.node("height:10px"));
      append_child(inner, p);
    }
    Element* outer = inner;
    for (u32 i = 1; i < 66; ++i) outer = t.node("", outer);
    iw_test_gutter_width_checks = iw_test_gutter_row_inspections = 0;
    t.run(t.node("display:flex;flex-direction:column", outer), 300, 240);
    // 0 checks for all 100 auto panels + 1 self-check per explicit-width panel.
    EXPECT_EQ(iw_test_gutter_width_checks, 10u);
    EXPECT_EQ(iw_test_gutter_row_inspections, 340u);
    u32 idx = 0;
    for (Element* p = inner->first; p; p = p->next, ++idx) {
      bool fit = idx < 100 && (idx % 2) == 0;
      EXPECT_EQ(p->gutters, fit ? 0 : GutterRight);
      EXPECT_EQ(scroll_max(p), (V2{0, fit ? 0.f : 20.f}));
      EXPECT_EQ(p->last->rect, R(0, 330, fit ? 300.f : 290.f, 10));
    }
  }
  // 2. Deep all-block chain with 200 overflowing panels caches the shared passing proof.
  {
    TestTree t;
    Element* panels = t.node("");
    for (u32 i = 0; i < 200; ++i) {
      Element* p = t.node("height:320px;overflow-y:auto");
      with_gutter(p, ScrollbarGutter::Auto);
      for (u32 j = 0; j < 34; ++j) append_child(p, t.node("height:10px"));
      append_child(panels, p);
    }
    layout_nested_panels(t, panels);
    // 64 shared block ancestors + 1 self-check per panel (264 total, not 65 * 200).
    EXPECT_EQ(iw_test_gutter_width_checks, 64u + 200u);
    EXPECT_EQ(t.stats.visits, 64u + 200u * 35u);
    for (Element* p = panels->first; p; p = p->next) {
      EXPECT_EQ(p->gutters, GutterRight);
      EXPECT_EQ(scroll_max(p), (V2{0, 20}));
      EXPECT_EQ(p->last->rect, R(0, 330, 290, 10));
    }
  }
  // 3. Deep max-content wrapper chain with 200 fitting panels compresses partial frontiers.
  {
    TestTree t;
    Element* inner = t.node("");
    for (u32 i = 0; i < 200; ++i) {
      Element* p = t.node("height:340px;overflow-y:auto");
      with_gutter(p, ScrollbarGutter::Auto);
      for (u32 j = 0; j < 34; ++j) append_child(p, t.node("height:10px"));
      append_child(inner, p);
    }
    Element* outer = inner;
    for (u32 i = 1; i < 66; ++i) outer = t.node("", outer);
    iw_test_gutter_width_checks = iw_test_gutter_row_inspections = 0;
    t.run(t.node("width:max-content;min-width:300px", outer), 300, 240);
    EXPECTF(iw_test_gutter_width_checks <= 300u, "width checks: %u", iw_test_gutter_width_checks);
    EXPECTF(iw_test_gutter_row_inspections <= 68u, "row inspections: %u", iw_test_gutter_row_inspections);
    for (Element* p = inner->first; p; p = p->next) {
      EXPECT_EQ(p->gutters, 0);
      EXPECT_EQ(scroll_max(p), V2{});
      EXPECT_EQ(p->last->rect, R(0, 330, 300, 10));
    }
  }
  // 4. display:contents cache entries key by definite flag so fixed siblings do not poison auto ones.
  {
    TestTree t;
    Element* contents = t.node("display:contents");
    Element* fixed = gutter_list(t, 34, "width:300px;height:320px;overflow-y:auto");
    Element* auto_p = gutter_list(t, 34, "height:320px;overflow-y:auto");
    Element* auto_p2 = gutter_list(t, 34, "height:320px;overflow-y:auto");
    append_child(contents, fixed);
    append_child(contents, auto_p);
    append_child(contents, auto_p2);
    Element* wrap = contents;
    for (u32 i = 0; i < 8; ++i) wrap = t.node("display:contents", wrap);
    Element* block = t.node("", wrap);
    iw_test_gutter_width_checks = iw_test_gutter_row_inspections = 0;
    t.run(t.node("width:max-content;min-width:300px", block), 300, 240);
    // fixed: 10 checks (WpPass, definite=true); auto_p: 12 checks (WpFail, definite=false);
    // auto_p2: hits cached WpFail directly on contents (e->parent) with 0 checks.
    EXPECT_EQ(iw_test_gutter_width_checks, 22u);
    EXPECT_EQ(fixed->gutters, GutterRight);
    EXPECT_EQ(auto_p->gutters, GutterRight);
    EXPECT_EQ(auto_p2->gutters, GutterRight);
    EXPECT_EQ(fixed->last->rect, R(0, 660, 290, 20));
    EXPECT_EQ(auto_p->last->rect, R(0, 660, 290, 20));
    EXPECT_EQ(auto_p2->last->rect, R(0, 660, 290, 20));
  }
}

TEST(ui_scrollbar_fix_first_solve_refresh_nested_rtl_and_constraints) {
  // 1. Incremental refresh through 66 clean stretched wrappers keeps assigned-width rejection.
  // An unchanged auto-width, fixed-height boundary stops rerun so outer wrappers stay in refresh().
  const char* refresh_outer_styles[] = {"", "display:inline"};
  for (const char* outer_css : refresh_outer_styles) {
    TestTree t;
    Element* inner = t.node("");
    Element* first = gutter_list(t, 34, "height:680px;overflow-y:auto");
    append_child(inner, first);
    Element* boundary = t.node("height:1400px", inner);
    Element* outer = boundary;
    for (u32 i = 1; i < 66; ++i) outer = t.node(i + 1 == 66 ? outer_css : "", outer);
    Element* root = t.node("display:flex;flex-direction:column", outer);
    t.run(root, 300, 240);
    Element* added = gutter_list(t, 34, "height:680px;overflow-y:auto");
    append_child(inner, added);
    mark_dirty(inner, DirtyLayout);
    t.stats = {};
    iw_test_gutter_width_checks = iw_test_gutter_row_inspections = 0;
    t.run(root, 300, 240);
    // Only boundary, inner, added, and added's 34 rows run(); outer 65 wrappers + root refresh().
    EXPECTF(t.stats.runs == 37u, "%s: %llu runs (outer wrappers must refresh, not rerun)", outer_css,
            (unsigned long long)t.stats.runs);
    EXPECT_EQ(iw_test_gutter_width_checks, 0u);
    EXPECT_EQ(iw_test_gutter_row_inspections, 0u);
    EXPECT_EQ(added->gutters, 0);
    EXPECT_EQ(added->rect, R(0, 680, 300, 680));
    EXPECT_EQ(added->last->rect, R(0, 660, 300, 20));
  }
  // 2. Nested scrollers: auto-width under stretched flex vs explicit-width outer scroller.
  for (u32 fixed_outer = 0; fixed_outer < 2; ++fixed_outer) {
    TestTree t;
    Element* inner = gutter_list(t, 34, "height:320px;overflow-y:auto");
    Element* outer_scroll = t.node(fixed_outer ? "width:300px;height:200px;overflow-y:auto" : "height:200px;overflow-y:auto", inner);
    with_gutter(outer_scroll, ScrollbarGutter::Auto);
    Element* wrap = t.node("", outer_scroll);
    iw_test_gutter_width_checks = iw_test_gutter_row_inspections = 0;
    t.run(t.node("display:flex;flex-direction:column", wrap), 300, 240);
    EXPECT_EQ(outer_scroll->gutters, GutterRight);
    EXPECT_EQ(inner->gutters, GutterRight);
    EXPECT_EQ(scroll_max(outer_scroll), (V2{0, 120}));
    EXPECT_EQ(scroll_max(inner), (V2{0, 360}));
    EXPECT_EQ(inner->rect, R(0, 0, 290, 320));
    EXPECT_EQ(inner->last->rect, R(0, 660, 280, 20));
    if (!fixed_outer) {
      EXPECT_EQ(iw_test_gutter_width_checks, 0u);
      EXPECT_EQ(iw_test_gutter_row_inspections, 0u);
    }
  }
  // 3. Horizontal + vertical auto gutters under stretched flex wrapper.
  {
    TestTree t;
    Element* panel = t.node("height:100px;overflow:auto");
    with_gutter(panel, ScrollbarGutter::Auto);
    append_child(panel, t.node("width:400px;height:200px"));
    Element* wrap = t.node("", panel);
    t.run(t.node("display:flex;flex-direction:column", wrap), 300, 240);
    EXPECT_EQ(panel->gutters, GutterRight | GutterBottom);
    EXPECT_EQ(scroll_max(panel), (V2{110, 110}));
  }
  // 4. RTL stretched wrapper: right-aligned child positioning with bounded width checks.
  const u32 rtl_heights[] = {340u, 320u};
  for (u32 h : rtl_heights) {
    TestTree t;
    auto with_rtl = [&](Element* el) {
      Style* copy = arena_new<Style>(scratch(), *el->style);
      copy->text.direction = Direction::Rtl;
      el->style = copy;
    };
    Element* inner = t.node("");
    with_rtl(inner);
    for (u32 i = 0; i < 20; ++i) {
      Element* p = t.node(h == 340 ? "height:340px;overflow-y:auto" : "height:320px;overflow-y:auto");
      with_gutter(p, ScrollbarGutter::Auto);
      with_rtl(p);
      for (u32 j = 0; j < 34; ++j) append_child(p, t.node("height:10px"));
      append_child(inner, p);
    }
    Element* narrow = t.node("width:200px;height:320px;overflow-y:auto");
    with_gutter(narrow, ScrollbarGutter::Auto);
    with_rtl(narrow);
    for (u32 j = 0; j < 34; ++j) append_child(narrow, t.node("height:10px"));
    append_child(inner, narrow);
    Element* outer = inner;
    for (u32 i = 1; i < 16; ++i) {
      outer = t.node("", outer);
      with_rtl(outer);
    }
    Element* root = t.node("display:flex;flex-direction:column", outer);
    with_rtl(root);
    iw_test_gutter_width_checks = iw_test_gutter_row_inspections = 0;
    t.run(root, 300, 240);
    // 0 checks for all 20 auto panels + 1 self-check for the explicit-width panel.
    EXPECT_EQ(iw_test_gutter_width_checks, 1u);
    EXPECT_EQ(iw_test_gutter_row_inspections, 34u);
    for (Element* p = inner->first; p != narrow; p = p->next) {
      EXPECT_EQ(p->gutters, h == 340 ? 0 : GutterRight);
      EXPECT_EQ(scroll_max(p), (V2{0, (f32)(340 - h)}));
      EXPECT_EQ(p->last->rect, R(0, 330, h == 340 ? 300.f : 290.f, 10));
    }
    EXPECT_EQ(narrow->rect.x0, 100.f);
    EXPECT_EQ(narrow->gutters, GutterRight);
    EXPECT_EQ(narrow->last->rect, R(0, 330, 190, 10));
  }
  // 5. Min/max-width constraints on wrappers in the chain.
  {
    const char* cases[] = {
        "width:300px;min-width:100px;max-width:400px",
        "width:300px;max-width:50%",
        "width:50%",
        "min-width:max-content",
    };
    for (u32 ci = 0; ci < 4; ++ci) {
      TestTree t;
      Element* inner = t.node("");
      for (u32 i = 0; i < 20; ++i) {
        Element* p = gutter_list(t, 34, "height:320px;overflow-y:auto");
        append_child(inner, p);
      }
      Element* mid = t.node(cases[ci], inner);
      Element* stretch = t.node("", mid);
      iw_test_gutter_width_checks = iw_test_gutter_row_inspections = 0;
      t.run(t.node("display:flex;flex-direction:column", stretch), 300, 240);
      f32 expected_w = ci == 2 ? 150.f : (ci == 1 ? 150.f : 300.f);
      for (Element* p = inner->first; p; p = p->next) {
        EXPECT_EQ(p->rect.w(), expected_w);
        EXPECT_EQ(p->gutters, GutterRight);
        EXPECT_EQ(scroll_max(p), (V2{0, 360}));
        EXPECT_EQ(p->last->rect, R(0, 660, expected_w - 10.f, 20));
      }
      // Case 0 has a definite px width in a block parent (seeds in 1 pass); cases 1-3 reject cleanly.
      EXPECTF(iw_test_gutter_width_checks <= 25u, "case %u: %u width checks", ci, iw_test_gutter_width_checks);
    }
  }
}

TEST(ui_scrollbar_fix_first_solve_width_rejection_bounds_row_work) {
  auto check = [](bool flex, u32 wrappers, bool positioned_tail) {
    TestTree t;
    Element* list = gutter_list(t, 1000, flex ? "width:300px;height:240px;overflow:auto" : "height:240px;overflow:auto");
    if (positioned_tail) append_child(list, t.node("position:absolute;width:0px;height:0px"));
    Element* child = list;
    for (u32 i = 0; i < wrappers; ++i) child = t.node(flex ? "display:contents" : "", child);
    Element* root = t.node(flex ? "display:flex;flex-direction:column" : "width:max-content;min-width:300px", child);
    iw_test_gutter_width_checks = iw_test_gutter_row_inspections = 0;
    t.run(root, 300, 240);
    EXPECT_EQ(iw_test_gutter_width_checks, wrappers + (flex ? 1u : 2u));
    if (!wrappers) EXPECT_EQ(iw_test_gutter_row_inspections, 0u);
    else EXPECTF(iw_test_gutter_row_inspections <= wrappers, "inspected %u rows", iw_test_gutter_row_inspections);
    EXPECT_EQ(list->gutters, GutterRight);
    EXPECT_EQ(scroll_max(list), (V2{0, 19760}));
  };
  check(true, 0, false);
  check(false, 0, false);
  check(true, 0, true);
  check(false, 8, false);
  check(true, 8, false);  // the fixed-width scroller's box parent is still flex
}

TEST(ui_scrollbar_fix_first_solve_row_rejection_bounds_ancestor_work) {
  TestTree t;
  Element* list = gutter_list(t, 1000);
  list->first->style = t.el("height:20px;position:relative")->style;
  Element* child = list;
  for (u32 i = 0; i < 8; ++i) child = t.node("display:contents", child);
  layout_nested_panels(t, child);
  EXPECT_EQ(iw_test_gutter_row_inspections, 1u);
  EXPECTF(iw_test_gutter_width_checks <= 2u, "checked %u widths", iw_test_gutter_width_checks);
  EXPECT_EQ(list->gutters, GutterRight);
  EXPECT_EQ(scroll_max(list), (V2{0, 19760}));
}

// Later layouts speculate with the gutter the scrollport ended with: one pass while the overflow
// state stays the same.
TEST(ui_scrollbar_fix_speculate_plain_resize) {
  TestTree t;
  Element* list = gutter_list(t, 1000);
  t.run(list, 300, 240);
  REQUIRE(list->gutters == GutterRight);
  t.stats = {};
  t.run(list, 320, 240);  // a viewport resize: no layout_invalidate
  EXPECT_EQ(t.stats.visits, 1001u);
  EXPECT_EQ(t.stats.runs, 1001u);
  EXPECT_EQ(list->gutters, GutterRight);
  EXPECT_EQ(list->last->rect.w(), 310.f);
  EXPECT_EQ(list->scroll_size().y, 20000.f);
}

TEST(ui_scrollbar_fix_speculate_row_edit) {
  TestTree t;
  Element* list = gutter_list(t, 1000);
  t.run(list, 300, 240);
  Element* row = list->first;
  for (u32 i = 0; i < 500; ++i) row = row->next;
  row->style = t.el("height:21px")->style;
  mark_dirty(row, DirtyLayout);
  t.stats = {};
  t.run(list, 300, 240);
  EXPECT(t.stats.visits <= 1001u);
  EXPECT_EQ(list->gutters, GutterRight);
  EXPECT_EQ(row->rect, R(0, 10000, 290, 21));
  EXPECT_EQ(list->scroll_size().y, 20001.f);
}

TEST(ui_scrollbar_fix_speculate_content_sized_rows) {
  TestTree t;
  Element* list = t.node("height:240px;overflow:auto");
  with_gutter(list, ScrollbarGutter::Auto);
  for (u32 i = 0; i < 1000; ++i) append_child(list, t.node("", t.node(i % 2 ? "height:22px" : "height:18px")));
  t.run(list, 300, 240);
  t.stats = {};
  t.run(list, 320, 240);
  EXPECT_EQ(t.stats.visits, 2001u);
  EXPECT_EQ(list->last->first->rect.w(), 310.f);
  EXPECT_EQ(list->scroll_size().y, 20000.f);
}

TEST(ui_scrollbar_fix_speculate_nested) {
  TestTree t;
  Element* list = gutter_list(t, 1000);
  Element* root = t.node("", t.node("height:30px"), list);
  t.run(root, 300, 300);
  REQUIRE(list->gutters == GutterRight);
  t.stats = {};
  t.run(root, 320, 300);
  EXPECT_EQ(t.stats.visits, 1003u);  // the root, the header, the list and its rows, once each
  EXPECT_EQ(list->last->rect.w(), 310.f);
}

// The overflow state flips: the speculated gutter goes away in one extra pass.
TEST(ui_scrollbar_fix_speculate_flip) {
  TestTree t;
  Element* list = gutter_list(t, 1000);
  t.run(list, 300, 240);
  while (list->child_count > 12) remove_child(list->last);
  mark_dirty(list, DirtyLayout);
  t.stats = {};
  t.run(list, 300, 240);
  EXPECT_EQ(list->gutters, 0);
  EXPECT_EQ(list->last->rect, R(0, 220, 300, 20));
  EXPECT_EQ(list->scroll_size().y, 240.f);
  EXPECT(t.stats.visits <= 2 * 13u);
  // And back: one more row overflows and brings the gutter back.
  append_child(list, t.node("height:20px"));
  mark_dirty(list, DirtyLayout);
  t.stats = {};
  t.run(list, 300, 240);
  EXPECT_EQ(list->gutters, GutterRight);
  EXPECT_EQ(list->last->rect, R(0, 240, 290, 20));
  EXPECT(t.stats.visits <= 2 * 14u);
  // A resize makes the speculated right gutter obsolete while it makes the content overflow
  // horizontally (95px in a 90px port): neither gutter may stay.
  Element* sc = t.node("width:110px;height:90px;overflow:auto", t.node("width:95px;height:95px"));
  with_gutter(sc, ScrollbarGutter::Auto);
  Element* root = t.node("", sc);
  t.run(root);
  REQUIRE(sc->gutters == GutterRight);
  sc->style = t.el("width:100px;height:100px;overflow:auto")->style;
  with_gutter(sc, ScrollbarGutter::Auto);
  mark_dirty(sc, DirtyLayout);
  t.stats = {};
  t.run(root);
  EXPECT_EQ(sc->gutters, 0);
  EXPECT_EQ(scroll_max(sc), V2{});
  EXPECT(t.stats.visits <= 2 * 3u);
  layout_invalidate(root);
  t.run(root);
  EXPECT_EQ(sc->gutters, 0);
}

// Content that overflows only without the gutter: a square as wide as the scrollport is 100px
// tall without the gutter (105px with its 5px sibling: overflows) and 90px with it (95px: fits).
// Like a layout from scratch it keeps the gutter, the same way every frame.
TEST(ui_scrollbar_fix_speculate_oscillation) {
  TestTree t;
  Element* square = t.node("aspect-ratio:1");
  Element* list = t.node("height:100px;overflow:auto", square, t.node("height:5px"));
  with_gutter(list, ScrollbarGutter::Auto);
  t.run(list, 100, 100);
  EXPECT_EQ(list->gutters, GutterRight);
  EXPECT_EQ(square->rect, R(0, 0, 90, 90));
  for (u32 frame = 0; frame < 3; ++frame) {
    layout_invalidate(list);
    t.stats = {};
    t.run(list, 100, 100);
    EXPECT_EQ(list->gutters, GutterRight);
    EXPECT_EQ(square->rect, R(0, 0, 90, 90));
    EXPECT_EQ(list->scroll_size(), (V2{90, 100}));
    EXPECT(t.stats.visits <= 2 * 3u);  // at most one extra pass
  }
}

// A scroller's first gutter solve starts without optional gutters: its max-content parent measures
// it before the solve starts, and a gutter that the solve adds lays the parent out again.
TEST(ui_scrollbar_fix_first_solve_max_content) {
  TestTree t;
  Element* sc = t.node("width:max-content;height:50px;overflow-y:auto", t.node("width:100px;height:100px"));
  with_gutter(sc, ScrollbarGutter::Overlay);
  Element* parent = t.node("width:max-content", sc);
  Element* root = t.node("", parent);
  t.run(root);
  REQUIRE(sc->rect.w() == 100.f);
  REQUIRE(sc->scroll_size().y == 100.f);
  with_gutter(sc, ScrollbarGutter::Auto);
  mark_dirty(sc, DirtyLayout);
  t.run(root);
  EXPECT_EQ(sc->gutters, GutterRight);
  EXPECT_EQ(sc->rect.w(), 110.f);
  EXPECT_EQ(parent->rect.w(), 110.f);
}

// Nor does the scroll size an earlier layout saw seed one: a 10px top border shrinks the port
// to 90px, which the old 100px scroll size (the old port: one 50px row) would overflow.
TEST(ui_scrollbar_fix_first_solve_border) {
  TestTree t;
  Element* sc = t.node("display:flex;flex-wrap:wrap;width:100px;height:100px;overflow-y:auto;overflow-x:hidden",
                       t.node("width:48px;height:50px"), t.node("width:48px;height:50px"));
  with_gutter(sc, ScrollbarGutter::Overlay);
  Element* root = t.node("", sc);
  t.run(root);
  REQUIRE(sc->scroll_size().y == 100.f);
  sc->style = t.el("display:flex;flex-wrap:wrap;width:100px;height:100px;overflow-y:auto;overflow-x:hidden;"
                   "border-top:10px solid")->style;
  with_gutter(sc, ScrollbarGutter::Auto);
  mark_dirty(sc, DirtyLayout);
  t.run(root);
  EXPECT_EQ(sc->gutters, 0);
  EXPECT_EQ(sc->last->rect.y0, sc->first->rect.y0);  // one row
  EXPECT_EQ(scroll_max(sc), V2{});
}

// Hidden and flattened scrollers have no box to solve: both keep their last visible decision.
TEST(ui_scrollbar_fix_hidden_keeps_decision) {
  TestTree t;
  Element* sc = t.node("display:flex;flex-wrap:wrap;width:100px;height:20px;overflow-y:auto;overflow-x:hidden",
                       t.node("width:48px;height:20px"), t.node("width:48px;height:20px"));
  with_gutter(sc, ScrollbarGutter::Auto);
  Element* root = t.node("", sc);
  t.run(root);
  REQUIRE(sc->gutters == 0);
  const Style* shown = sc->style;
  Style* hidden = arena_new<Style>(scratch());
  *hidden = *shown;
  const struct { Display display; Overflow overflow; } boxless[] = {
    {Display::None, Overflow::Auto}, {Display::None, Overflow::Scroll}, {Display::Contents, Overflow::Auto},
  };
  for (auto state : boxless) {
    hidden->layout.display = state.display;
    hidden->layout.overflow_y = state.overflow;
    sc->style = hidden;
    mark_dirty(sc, DirtyLayout);
    t.run(root);
    EXPECT_EQ(sc->rect, Rect{});
    EXPECT_EQ(sc->gutters, 0);
    sc->style = shown;
    mark_dirty(sc, DirtyLayout);
    t.run(root);
    EXPECT_EQ(sc->gutters, 0);
    EXPECT_EQ(scrollport_local(sc, shown->layout), R(0, 0, 100, 20));
    EXPECT_EQ(sc->last->rect, R(48, 0, 48, 20));
    EXPECT_EQ(sc->scroll_size().y, 20.f);
    EXPECT_EQ(scroll_max(sc), V2{});
  }
}

TEST(ui_scrollbar_fix_contents_root_has_box) {
  TestTree t;
  Element* fill = t.node("", t.node("width:110px;height:40px"));
  Element* root = t.node("display:contents;width:100px;height:20px;overflow-y:scroll;overflow-x:hidden", fill);
  with_gutter(root, ScrollbarGutter::Auto);
  t.run(root);
  EXPECT_EQ(fill->rect.w(), 90.f);
  EXPECT_EQ(scrollport_local(root, root->style->layout), R(0, 0, 90, 20));
  EXPECT_EQ(scroll_max(root), (V2{20, 20}));
}

// A parent can read a scroller's width from its style before the scroller's first solve starts: a
// content-box width grows by the gutter, so that solve starts without it and the parent sees it.
TEST(ui_scrollbar_fix_first_solve_content_box) {
  TestTree t;
  Element* sc = t.node("box-sizing:content-box;width:100px;height:20px;overflow-y:auto", t.node("height:30px"));
  with_gutter(sc, ScrollbarGutter::Auto);
  Element* parent = t.node("width:max-content", sc);
  Element* root = t.node("", parent);
  t.run(root);
  EXPECT_EQ(sc->gutters, GutterRight);
  EXPECT_EQ(sc->rect.w(), 110.f);
  EXPECT_EQ(parent->rect.w(), 110.f);
}

// An absolutely positioned child overflows horizontally only without the right gutter (325px at
// 320px, 305px at 310px): a first layout adds both gutters, as one from scratch does.
TEST(ui_scrollbar_fix_first_solve_positioned) {
  TestTree t;
  Element* sc = t.node("position:relative;height:20px;overflow:auto", t.node("height:30px"),
                       t.node("position:absolute;left:0px;top:0px;height:1px;width:calc(200% - 315px)"));
  with_gutter(sc, ScrollbarGutter::Auto);
  t.run(sc, 320, 20);
  EXPECT_EQ(sc->gutters, GutterRight | GutterBottom);
}

// A descendant's negative margin collapses through its row: two 60px rows end at 100px at 100px
// wide (-20px) but at 102px beside a gutter (-18px). A first layout has no gutter.
TEST(ui_scrollbar_fix_first_solve_collapsing_margin) {
  TestTree t;
  Element* sc = t.node("height:100px;overflow-y:auto;overflow-x:hidden", t.node("height:60px"),
                       t.node("height:60px", t.node("margin-top:-20%;height:1px")));
  with_gutter(sc, ScrollbarGutter::Auto);
  t.run(sc, 100, 100);
  EXPECT_EQ(sc->gutters, 0);
  EXPECT_EQ(sc->last->rect.y0, 40.f);
}

// The first-gutter shortcut accepts one shape only (proven_overflow_y). The shapes below are
// outside it and take the general path: they start without a gutter.

// An absolutely positioned scroller sized by its insets: placement reads its width from the
// style, so a seeded gutter would leave its content-box min-width 10px short.
TEST(ui_scrollbar_fix_first_solve_absolute) {
  TestTree t;
  Element* sc = t.node("position:absolute;left:0px;right:0px;box-sizing:content-box;min-width:100px;height:20px;"
                       "overflow-y:auto;overflow-x:hidden",
                       t.node("height:30px"));
  with_gutter(sc, ScrollbarGutter::Auto);
  Element* root = t.node("position:relative;width:80px;height:100px", sc);
  t.run(root);
  EXPECT_EQ(sc->gutters, GutterRight);
  EXPECT_EQ(sc->rect.w(), 110.f);
}

// A nested scroller decides its own gutter at the width a solve from scratch gives it first:
// 100px wide its square overflows 95px, which a seeded outer gutter would hide.
TEST(ui_scrollbar_fix_first_solve_nested_scroller) {
  TestTree t;
  Element* inner = t.node("height:95px;overflow-y:auto;overflow-x:hidden", t.node("aspect-ratio:1"));
  Element* outer = t.node("width:100px;height:90px;overflow-y:auto;overflow-x:hidden", inner);
  with_gutter(inner, ScrollbarGutter::Auto);
  with_gutter(outer, ScrollbarGutter::Auto);
  t.run(t.node("", outer));
  EXPECT_EQ(outer->gutters, GutterRight);
  EXPECT_EQ(inner->gutters, GutterRight);
}

TEST(ui_scrollbar_fix_nested_local_bottom) {
  TestTree t;
  for (u32 siblings = 0; siblings <= 1; ++siblings) {
    Element* row = t.node("width:95px;height:1px");
    Element* inner = t.node("height:110px;overflow-x:auto;overflow-y:hidden", row);
    Element* root = t.node("width:100px;height:100px;overflow-y:auto;overflow-x:hidden", inner);
    if (siblings) append_child(root, t.node("height:3px"));
    with_gutter(inner, ScrollbarGutter::Auto);
    with_gutter(root, ScrollbarGutter::Auto);
    t.run(root, 100, 100);
    EXPECT_EQ(root->gutters, GutterRight);
    EXPECT_EQ(inner->gutters, GutterBottom);
    EXPECT_EQ(inner->rect, R(0, 0, 90, 110));
    EXPECT_EQ(scrollport_local(inner, inner->style->layout), R(0, 0, 90, 100));
    EXPECT_EQ(row->rect, R(0, 0, 95, 1));
    if (siblings) EXPECT_EQ(root->last->rect, R(0, 110, 90, 3));
    EXPECT_EQ(scroll_max(inner), (V2{5, 0}));
    EXPECT_EQ(scroll_max(root), (V2{0, siblings ? 13.f : 10.f}));
    EXPECT(t.stats.visits <= 2 * (3 + siblings) + 2);  // two root passes plus at most one two-box retry
    t.stats = {};
    t.run(root, 100, 100);
    EXPECT_EQ(t.stats.visits, 0u);
    EXPECT_EQ(inner->gutters, GutterBottom);
    EXPECT_EQ(root->gutters, GutterRight);
  }
}

TEST(ui_scrollbar_fix_nested_local_baseline) {
  TestTree t;
  constexpr u32 rows = 1000;
  Element* first = t.node("width:95px;height:50%");
  Element* text = t.text("display:block;width:95px;height:1px;line-height:1px", "x");
  Element* inner = t.node("height:110px;overflow-x:auto;overflow-y:hidden", first, text);
  for (u32 i = 2; i < rows; ++i) append_child(inner, t.node("width:95px;height:1px"));
  Element* sibling = t.node("height:3px");
  Element* root = t.node("width:100px;height:100px;overflow-y:auto;overflow-x:hidden", inner, sibling);
  with_gutter(inner, ScrollbarGutter::Auto);
  with_gutter(root, ScrollbarGutter::Auto);
  t.run(root, 100, 100);
  EXPECT_EQ(root->gutters, GutterRight);
  EXPECT_EQ(inner->gutters, GutterBottom);
  EXPECT_EQ(first->rect, R(0, 0, 95, 50));
  EXPECT_EQ(text->rect, R(0, 50, 95, 1));
  EXPECT_EQ(inner->baseline, 50.75f);
  EXPECT_EQ(root->baseline, inner->baseline);
  EXPECT_EQ(sibling->rect, R(0, 110, 90, 3));
  if (test::verbose()) printf("  baseline: %llu visits, %llu runs, %llu hits\n",
                              (unsigned long long)t.stats.visits, (unsigned long long)t.stats.runs, (unsigned long long)t.stats.hits);
  EXPECT(t.stats.visits <= 3 * (rows + 3) + 1);  // the parent can reuse the completed retry
}

TEST(ui_scrollbar_fix_nested_local_baseline_boundary) {
  u64 control = 0;
  constexpr u32 counts[] = {0, 1000};
  for (u32 siblings : counts) {
    TestTree t;
    Element* row = t.node("width:95px;height:50%");
    auto label = [&] { return t.text("display:block;height:1px;line-height:1px", "x"); };
    Element* inner = t.node("height:110px;overflow-x:auto;overflow-y:hidden", row, label());
    Element* parent = t.node("width:90px;height:120px", label(), inner, label());
    Element* root = t.node("", parent);
    for (u32 i = 0; i < siblings; ++i) append_child(root, t.node("height:3px"));
    with_gutter(inner, ScrollbarGutter::Auto);
    t.run(root, 100, 100);
    EXPECT_EQ(inner->gutters, GutterBottom);
    EXPECT_EQ(inner->baseline, 50.75f);
    EXPECT_EQ(parent->baseline, 0.75f);
    EXPECT_EQ(root->last->rect.y1, 120.f + 3 * siblings);
    if (test::verbose()) printf("  boundary, %u siblings: %llu visits\n", siblings, (unsigned long long)t.stats.visits);
    if (!siblings) control = t.stats.visits;
    else EXPECT_EQ(t.stats.visits, control + siblings);  // only the initial placement
  }
}

TEST(ui_scrollbar_fix_nested_local_equal_bounds) {
  TestTree t;
  Element* row = t.node("width:95px;height:50%;min-height:1px");
  Element* inner = t.node("height:auto;min-height:110px;max-height:110px;overflow-x:auto;overflow-y:hidden", row);
  Element* sibling = t.node("height:3px");
  Element* root = t.node("width:100px;height:100px;overflow-y:auto;overflow-x:hidden", inner, sibling);
  with_gutter(inner, ScrollbarGutter::Auto);
  with_gutter(root, ScrollbarGutter::Auto);
  t.run(root, 100, 100);
  EXPECT_EQ(root->gutters, GutterRight);
  EXPECT_EQ(inner->gutters, GutterBottom);
  EXPECT_EQ(scrollport_local(inner, inner->style->layout), R(0, 0, 90, 100));
  EXPECT_EQ(row->rect, R(0, 0, 95, 1));  // equal bounds do not give its percentage height a basis
  EXPECT_EQ(sibling->rect, R(0, 110, 90, 3));
  if (test::verbose()) printf("  equal bounds: %llu visits\n", (unsigned long long)t.stats.visits);
  EXPECT(t.stats.visits <= 10);  // two root passes and a two-box retry
}

TEST(ui_scrollbar_fix_nested_local_capped_auto) {
  constexpr u32 counts[] = {1, 1000};
  for (u32 siblings : counts) {
    TestTree t;
    Element* row = t.node("width:95px;height:120px");
    Element* inner = t.node("height:auto;max-height:110px;overflow-x:auto;overflow-y:hidden", row);
    Element* root = t.node("width:100px;height:100px;overflow-y:auto;overflow-x:hidden", inner);
    for (u32 i = 0; i < siblings; ++i) append_child(root, t.node("height:3px"));
    with_gutter(inner, ScrollbarGutter::Auto);
    with_gutter(root, ScrollbarGutter::Auto);
    t.run(root, 100, 100);
    EXPECT_EQ(root->gutters, GutterRight);
    EXPECT_EQ(inner->gutters, GutterBottom);
    EXPECT_EQ(inner->rect, R(0, 0, 90, 110));
    EXPECT_EQ(scrollport_local(inner, inner->style->layout), R(0, 0, 90, 100));
    EXPECT_EQ(row->rect, R(0, 0, 95, 120));
    EXPECT_EQ(inner->next->rect, R(0, 110, 90, 3));
    EXPECT_EQ(root->last->rect.y1, 110.f + 3 * siblings);
    if (test::verbose()) printf("  capped auto, %u following: %llu visits\n", siblings, (unsigned long long)t.stats.visits);
    EXPECT(t.stats.visits <= 2 * (3 + siblings) + 2);
  }
}

TEST(ui_scrollbar_fix_nested_local_parent_size) {
  TestTree t;
  Element* row = t.node("width:95px;height:50%");
  Element* inner = t.node("height:110px;box-sizing:content-box;overflow-x:auto;overflow-y:hidden", row);
  constexpr u32 rows = 1000;
  for (u32 i = 1; i < rows; ++i) append_child(inner, t.node("width:95px;height:1px"));
  Element* sibling = t.node("height:3px");
  Element* root = t.node("width:100px;height:100px;overflow-y:auto;overflow-x:hidden", inner, sibling);
  with_gutter(inner, ScrollbarGutter::Auto);
  with_gutter(root, ScrollbarGutter::Auto);
  t.run(root, 100, 100);
  EXPECT_EQ(root->gutters, GutterRight);
  EXPECT_EQ(inner->gutters, GutterBottom);
  EXPECT_EQ(inner->rect, R(0, 0, 90, 120));
  EXPECT_EQ(row->rect, R(0, 0, 95, 55));
  EXPECT_EQ(sibling->rect, R(0, 120, 90, 3));
  EXPECT_EQ(scroll_max(root), (V2{0, 23}));
  EXPECT(t.stats.visits <= 3 * (rows + 3));  // three passes over the rows, root, scroller and sibling
}

TEST(ui_scrollbar_fix_nested_local_auto_height) {
  constexpr u32 rows = 1000;
  const char* styles[] = {"height:auto;overflow-x:auto;overflow-y:hidden",
                          "box-sizing:content-box;max-height:1000px;overflow-x:auto;overflow-y:hidden"};
  for (const char* style : styles) {
    TestTree t;
    Element* inner = t.node(style);
    for (u32 i = 0; i < rows; ++i) append_child(inner, t.node("width:95px;height:1px"));
    Element* sibling = t.node("height:3px");
    Element* root = t.node("width:100px;height:100px;overflow-y:auto;overflow-x:hidden", inner, sibling);
    with_gutter(inner, ScrollbarGutter::Auto);
    with_gutter(root, ScrollbarGutter::Auto);
    t.run(root, 100, 100);
    EXPECT_EQ(root->gutters, GutterRight);
    EXPECT_EQ(inner->gutters, GutterBottom);
    EXPECT_EQ(inner->rect, R(0, 0, 90, 1010));
    EXPECT_EQ(scrollport_local(inner, inner->style->layout), R(0, 0, 90, 1000));
    EXPECT_EQ(sibling->rect, R(0, 1010, 90, 3));
    EXPECT(t.stats.visits <= 3 * (rows + 3));  // no discarded local pass over the rows
  }
}

// An absolute display:contents wrapper is flattened into the flow: its child's -20% margin
// keeps two 60px rows inside 100px at 100px wide (102px beside a gutter).
TEST(ui_scrollbar_fix_first_solve_contents_wrapper) {
  TestTree t;
  Element* sc = t.node("width:100px;height:100px;overflow-y:auto;overflow-x:hidden",
                       t.node("position:absolute;display:contents", t.node("height:0px;margin-top:-20%")),
                       t.node("height:60px"), t.node("height:60px"));
  with_gutter(sc, ScrollbarGutter::Auto);
  t.run(t.node("", sc));
  EXPECT_EQ(sc->gutters, 0);
  EXPECT_EQ(sc->last->rect.y1, 100.f);
}

// A border taller than the height leaves no room: the row's -10% margin ends it at the top of
// the 0px port at 100px wide (1px below it beside a gutter): no gutter.
TEST(ui_scrollbar_fix_first_solve_negative_port) {
  TestTree t;
  Element* sc = t.node("width:100px;height:5px;border-top:10px solid;overflow-y:auto;overflow-x:hidden",
                       t.node("height:10px;margin-top:-10%"));
  with_gutter(sc, ScrollbarGutter::Auto);
  t.run(t.node("", sc));
  EXPECT_EQ(sc->gutters, 0);
}

// A max-content parent reads an auto-width scroller's content: 100px of padding without the
// gutter in the general path's first pass, whose -100% margin then overflows the parent.
TEST(ui_scrollbar_fix_first_solve_intrinsic_parent) {
  TestTree t;
  Element* sc = t.node("height:205px;padding-left:100px;margin-top:-100%;overflow-y:auto;overflow-x:hidden",
                       t.node("height:220px"));
  Element* root = t.node("width:max-content;height:100px;overflow-y:auto;overflow-x:hidden", sc);
  with_gutter(sc, ScrollbarGutter::Auto);
  with_gutter(root, ScrollbarGutter::Auto);
  t.run(root);
  EXPECT_EQ(root->gutters, GutterRight);
  EXPECT_EQ(root->rect.w(), 120.f);
}

// A seeded gutter beside 100px of padding would grow the child to 110px in the parent's
// first pass. Once the parent adds its right gutter, the child's relative offset moves it left.
TEST(ui_scrollbar_fix_first_solve_padding_fills_width) {
  for (u32 general = 0; general < 2; ++general) {
    TestTree t;
    Element* row = t.node(general ? "height:80px;min-width:0px" : "height:80px");
    Element* child = t.node("height:60px;padding-left:100px;position:relative;left:calc(200% - 200px);"
                            "overflow-x:hidden;overflow-y:auto", row);
    Element* parent = t.node("width:100px;height:50px;overflow:auto", child);
    with_gutter(child, ScrollbarGutter::Auto);
    with_gutter(parent, ScrollbarGutter::Auto);
    t.run(parent);
    EXPECT_EQ(child->rect, R(-20, 0, 110, 60));
    EXPECT_EQ(parent->scroll_size(), (V2{90, 60}));
    EXPECT_EQ(parent->gutters, GutterRight);
    EXPECT_EQ(scrollport_local(parent, parent->style->layout), R(0, 0, 90, 50));
    EXPECT_EQ(scroll_max(parent), (V2{0, 10}));
  }
}

// Margin + padding + border + gutter is exactly 100px. One pixel less needs the general solve.
TEST(ui_scrollbar_fix_first_solve_margin_box_fit) {
  for (u32 width = 99; width <= 100; ++width) {
    TestTree t;
    Element* sc = t.node("margin-left:10px;padding-left:70px;border-right:10px solid;height:60px;overflow-y:auto",
                         t.node("height:80px"));
    with_gutter(sc, ScrollbarGutter::Auto);
    t.run(sc, (f32)width, 60);
    EXPECT_EQ(sc->gutters, GutterRight);
    EXPECT_EQ(sc->rect, R(10, 0, 90, 60));
    EXPECT_EQ(t.stats.visits, width == 100 ? 2u : 4u);
  }
}

// A list outside the shape (one out of flow child) lays out like the accepted one, in the
// general path's two passes.
TEST(ui_scrollbar_fix_first_solve_rejected_matches) {
  TestTree t;
  Element* fast = gutter_list(t, 1000);
  t.run(fast, 300, 240);
  Element* slow = gutter_list(t, 1000);
  append_child(slow, t.node("position:absolute;width:0px;height:0px"));
  t.stats = {};
  t.run(slow, 300, 240);
  EXPECT_EQ(t.stats.visits, 2 * 1002u);
  EXPECT_EQ(slow->gutters, fast->gutters);
  EXPECT_EQ(slow->scroll_size(), fast->scroll_size());
  Element* b = fast->first;
  for (Element* a = slow->first; b; a = a->next, b = b->next) {
    if (!(a->rect == b->rect)) {
      EXPECT_EQ(a->rect, b->rect);
      break;
    }
  }
}

TEST(ui_scrollbar_fix_auto_history) {
  TestTree t;
  Element* child = t.node("width:200px;height:200px");
  Element* sc = t.node("width:100px;height:100px;overflow:auto", child);
  with_gutter(sc, ScrollbarGutter::Auto);
  Element* root = t.node("", sc);
  t.run(root);
  u32 changed = 0;
  layout_observe(sc, [count = &changed](Element*) { ++*count; });
  child->style = t.el("width:95px;height:95px")->style;
  mark_dirty(child, DirtyLayout);
  t.run(root);
  EXPECT_EQ(sc->gutters, 0);
  EXPECT_EQ(scroll_max(sc), V2{});
  EXPECT_EQ(changed, 1u);  // same border box, but the client area grew from 90 to 100
}

TEST(ui_scrollbar_fix_nested_auto) {
  TestTree t;
  Element* inner = t.node("height:100px;overflow:auto", t.node("width:95px;height:95px"));
  Element* outer = t.node("width:100px;height:100px;overflow:auto", inner, t.node("height:1px"));
  with_gutter(inner, ScrollbarGutter::Auto);
  with_gutter(outer, ScrollbarGutter::Auto);
  t.run(t.node("", outer));
  EXPECT_EQ(inner->gutters, GutterRight | GutterBottom);
}

TEST(ui_scrollbar_fix_final_clamp) {
  TestTree t;
  Element* child = t.node("width:210px;height:20px");
  Element* sc = t.node("width:100px;height:100px;overflow:auto", child);
  with_gutter(sc, ScrollbarGutter::Auto);
  Element* root = t.node("", sc);
  t.run(root);
  REQUIRE(scroll_to(sc, {110, 0}));
  child->style = t.el("width:200px;height:200px")->style;
  mark_dirty(child, DirtyLayout);
  t.run(root);
  EXPECT_EQ(scroll_max(sc).x, 110.f);
  EXPECT_EQ(sc->scroll().x, 110.f);
}

TEST(ui_scrollbar_fix_fixed_content_box) {
  TestTree t;
  Element* a = t.node("box-sizing:content-box;width:100px;height:100px;overflow-y:auto");
  Element* b = t.node("box-sizing:content-box;width:50%;height:100px;overflow-y:auto");
  with_gutter(a, ScrollbarGutter::Stable);
  with_gutter(b, ScrollbarGutter::Stable);
  t.run(t.node("width:200px", a,b));
  EXPECT_EQ(a->rect.w(), b->rect.w());
  EXPECT_EQ(a->rect.w(), 110.f);
}

TEST(ui_scrollbar_fix_clip_axis) {
  TestTree t;
  for (u32 clip = 0; clip < 2; ++clip) {
    Element* sc = t.node(clip ? "width:100px;height:100px;overflow-y:auto;overflow-x:clip" :
                               "width:100px;height:100px;overflow-y:auto;overflow-x:hidden",
                         t.node("width:100px;height:200px"));
    with_gutter(sc, ScrollbarGutter::Stable);
    t.run(t.node("", sc));
    EXPECT_EQ(scroll_max(sc).x, clip ? 0.f : 10.f);
    scroll_to(sc, {10,0});
    EXPECT_EQ(sc->scroll().x, clip ? 0.f : 10.f);
  }
}

TEST(ui_layout_stable_gutters_scroll_range) {
  TestTree t;
  Element* sc = t.node("overflow:auto;width:100px;height:100px", t.node("width:200px;height:200px"));
  ScrollbarStyle bars;
  bars.gutter = ScrollbarGutter::Stable;
  Style style = *sc->style;
  style.scrollbar = &bars;
  sc->style = &style;
  sc->set_scroll({999, 999});
  t.run(t.node("", sc));
  EXPECT_EQ(sc->scroll(), (V2{110, 110}));
  EXPECT_EQ(scroll_max(sc), sc->scroll());
  sc->set_scroll({});
  REQUIRE(scroll_to(sc, {999, 999}));
  EXPECT_EQ(sc->scroll(), (V2{110, 110}));
}

TEST(ui_layout_display_none_and_contents) {
  TestTree t;
  Element* hidden = t.node("display:none;height:100px", t.node("height:10px"));
  Element* k1 = t.node("width:20px;height:10px");
  Element* k2 = t.node("width:30px;height:10px");
  Element* contents = t.node("display:contents", k1, k2);
  Element* row = t.node("display:flex;padding:5px", hidden, contents);
  t.run(t.node("", row));
  EXPECT_EQ(hidden->rect, Rect{});
  EXPECT_EQ(contents->rect, Rect{});
  EXPECT_EQ(k1->rect, R(5, 5, 20, 10));
  EXPECT_EQ(k2->rect, R(25, 5, 30, 10));
}

// ------------------------------------------------------------------------------------------
// Incremental layout

// Rect, baseline and scroll outputs of a subtree, in tree order.
struct Snapshot {
  Array<Rect> rects;
  Array<f32> baselines;
  Array<V2> scroll;
  void take(Element* e) {
    rects.push(e->rect);
    baselines.push(e->baseline);
    scroll.push(e->scroll_size());
    if (e->style->layout.display == Display::None) return;
    for (Element* c = e->first; c; c = c->next) take(c);
  }
};

static void clear_paint(Element* e) {
  e->dirty &= (u16) ~(DirtyPaint | DirtyPaintBelow);
  for (Element* c = e->first; c; c = c->next) clear_paint(c);
}

TEST(ui_layout_incremental_noop_and_boundary) {
  TestTree t;
  Element* tx = t.text("", "hello");
  Element* box = t.node("width:200px;height:100px;overflow:hidden", tx);
  Element* sib = t.node("flex:1;height:20px", t.text("", "sibling text"));
  Element* row = t.node("display:flex;gap:8px", box, sib);
  Element* root = t.node("display:flex;flex-direction:column", t.node("height:40px"), row, t.node("height:40px"));
  t.run(root);
  EXPECT_EQ(box->rect, R(0, 0, 200, 100));
  // Nothing dirty: nothing runs.
  t.stats = {};
  t.run(root);
  EXPECT_EQ(t.stats.runs, 0);
  EXPECT_EQ(t.stats.visits, 0);
  // A text change inside a fixed-size box lays out the box and the text only.
  tx->text = cstr("hello world, longer");
  mark_dirty(tx, DirtyLayout);
  t.stats = {};
  t.run(root);
  EXPECT_EQ(t.stats.runs, 2);
  EXPECT(t.stats.visits <= 5);  // the path to the box (refreshed in place), the box, its text
  EXPECT_EQ(tx->rect.w(), 19 * 8);
  EXPECT(!(root->dirty & (DirtyLayout | DirtyLayoutBelow)) && !(tx->dirty & DirtyLayout));
  // Without a boundary the ancestors run again and the unchanged siblings hit their caches.
  Element* stx = sib->first;
  stx->text = cstr("x");
  mark_dirty(stx, DirtyLayout);
  t.stats = {};
  t.run(root);
  EXPECT(t.stats.runs >= 3 && t.stats.runs <= 8);
  EXPECT(t.stats.hits >= 3);
  EXPECT_EQ(box->rect, R(0, 0, 200, 100));
}

// Moves style_generation(): a style is resolved, released and swept until its memory is freed.
static void free_a_style() {
  u32 g = style_generation();
  Document doc;
  Element el;
  el.classes = "w-[321.5px] h-[12.25px]";  // a style no other test makes
  doc.root = &el;
  resolve_styles(&doc, {}, nullptr);
  style_release(&el);
  for (u32 i = 0; i < 8 && style_generation() == g; i++) style_sweep();
  EXPECT(style_generation() != g);
}

// After a sweep a new style can get a freed one's address. What layout derived from the old style
// (margins, padding, fixed sizes) must not be taken for the new one: caches compare the style
// generation with the pointer.
TEST(ui_layout_style_address_reused_after_a_sweep) {
  TestTree t;
  Element* a = t.node("width:100px;height:20px;margin:4px");
  Element* root = t.node("display:flex;flex-direction:column;align-items:flex-start", a);
  t.run(root);
  EXPECT_EQ(a->rect, R(4, 4, 100, 20));
  // Another style at the same address, as after a sweep (which moved the generation), and the
  // cascade marked the layout change.
  Style* st = const_cast<Style*>(a->style);
  *st = Style{};
  st->text.line_height = 20;
  REQUIRE(parse_css("width:160px;height:30px;margin:10px", *st, scratch(), &t.err));
  free_a_style();
  mark_dirty(a, DirtyLayout);
  t.run(root);
  EXPECT_EQ(a->rect, R(10, 10, 160, 30));
}

TEST(ui_layout_incremental_baseline_propagates) {
  TestTree t;
  // A fixed-size box in a baseline-aligned row: its baseline moves when its content does.
  Element* inner = t.node("height:10px");
  Element* box = t.node("width:50px;height:50px", inner, t.node("display:inline-block;width:10px;height:10px"));
  Element* other = t.node("width:30px", t.node("display:inline-block;width:10px;height:30px"));
  Element* row = t.node("display:flex;align-items:baseline", box, other);
  t.run(t.node("", row));
  EXPECT_EQ(box->rect.y0, 10);  // baselines at 20 (box) and 30 (other)
  inner->style = t.el("height:30px")->style;
  mark_dirty(inner, DirtyLayout);
  t.run(row->parent);
  EXPECT_EQ(box->rect.y0, 0);   // box baseline 40 now: other moves down
  EXPECT_EQ(other->rect.y0, 10);
}

TEST(ui_layout_incremental_out_of_flow) {
  TestTree t;
  Element* pop_text = t.text("", "menu");
  Element* pop = t.node("position:absolute;top:100%;left:0", pop_text);
  Element* trigger = t.node("position:relative;width:100px;height:30px", pop);
  Element* rest = t.node("height:500px");
  Element* root = t.node("", trigger, rest);
  t.run(root);
  EXPECT_EQ(pop->rect, R(0, 30, 32, 20));
  pop_text->text = cstr("menu item");
  mark_dirty(pop_text, DirtyLayout);
  t.stats = {};
  t.run(root);
  EXPECT_EQ(pop->rect, R(0, 30, 72, 20));
  EXPECT(t.stats.runs <= 2);  // the popup and its text only
  EXPECT_EQ(rest->rect, R(0, 30, 800, 500));
}

TEST(ui_layout_incremental_out_of_flow_overflow) {
  TestTree t;
  // An absolutely positioned box appears and disappears under a fixed-size box: its containing
  // block (a scroller) is refreshed in place each time and its scroll size must follow.
  Element* x = t.node("width:10px;height:10px");
  Element* p = t.node("width:50px;height:50px", x);
  Element* sc = t.node("position:relative;width:100px;height:100px;overflow:auto", p);
  Element* root = t.node("", sc);
  t.run(root);
  EXPECT_EQ(sc->scroll_size(), (V2{100, 100}));
  x->style = t.el("position:absolute;left:300px;top:0;width:10px;height:10px")->style;
  mark_dirty(x, DirtyLayout);
  t.run(root);
  EXPECT_EQ(x->rect, R(300, 0, 10, 10));
  EXPECT_EQ(sc->scroll_size(), (V2{310, 100}));
  x->style = t.el("width:10px;height:10px")->style;
  mark_dirty(x, DirtyLayout);
  t.run(root);
  EXPECT_EQ(x->rect, R(0, 0, 10, 10));
  EXPECT_EQ(sc->scroll_size(), (V2{100, 100}));
}

TEST(ui_layout_positioned_span_flex_item_contains_its_absolute_boxes) {
  // A positioned span in a flex row is a block box (flex items are blockified), the containing
  // block of its absolute children. When the row's layout is reused while its parent runs again,
  // the out of flow boxes it queues for a containing block above (live) must not include the
  // span's.
  TestTree t;
  Element* sel = t.node("position:absolute;inset:0");
  Element* label = t.node("width:60px;height:32px");
  Element* dd = t.span("position:relative;border:1px solid", sel, label);
  Element* live = t.node("position:absolute;width:1px;height:1px");
  Element* row = t.node("display:flex;align-items:center;width:300px;height:40px", dd, live);
  Element* note_text = t.text("", "x");
  Element* note = t.node("", note_text);
  Element* root = t.node("position:relative;padding:20px", row, note);
  t.run(root);
  EXPECT_EQ(dd->rect, R(0, 3, 62, 34));
  EXPECT_EQ(sel->rect, R(1, 1, 60, 32));
  note_text->text = cstr("x y z");
  mark_dirty(note_text, DirtyLayout);
  t.run(root);
  EXPECT_EQ(sel->rect, R(1, 1, 60, 32));
  EXPECT_EQ(dd->rect, R(0, 3, 62, 34));
}

TEST(ui_layout_viewport_and_fixed) {
  TestTree t;
  Element* bar = t.node("position:fixed;left:0;right:0;bottom:0;height:40px");
  Element* root = t.node("height:100%", t.node("height:20px"), bar);
  t.run(root, 800, 600);
  EXPECT_EQ(bar->rect, R(0, 560, 800, 40));
  EXPECT_EQ(root->rect.h(), 600);
  t.run(root, 1000, 700);
  EXPECT_EQ(bar->rect, R(0, 660, 1000, 40));
  EXPECT_EQ(root->rect, R(0, 0, 1000, 700));
}

TEST(ui_layout_display_none_toggle) {
  TestTree t;
  Element* tx = t.text("", "abc");
  Element* panel = t.node("display:none", tx);
  Element* after = t.node("height:10px");
  Element* root = t.node("", panel, after);
  t.run(root);
  EXPECT_EQ(after->rect.y0, 0);
  // A change inside the hidden subtree waits; showing it lays it out with the change.
  tx->text = cstr("abcdef");
  mark_dirty(tx, DirtyLayout);
  t.run(root);
  EXPECT_EQ(after->rect.y0, 0);
  panel->style = t.el("")->style;
  mark_dirty(panel, DirtyLayout);
  t.run(root);
  EXPECT_EQ(tx->rect, R(0, 0, 48, 20));
  EXPECT_EQ(after->rect.y0, 20);
  panel->style = t.el("display:none")->style;
  mark_dirty(panel, DirtyLayout);
  t.run(root);
  EXPECT_EQ(after->rect.y0, 0);
  EXPECT_EQ(panel->rect, Rect{});
}

// Random trees and mutations: incremental layout must equal a full relayout, and every element
// whose box changed must be marked for paint.
TEST(ui_layout_incremental_matches_full) {
  static const char* kStyles[] = {
      "",
      "display:flex;gap:4px",
      "display:flex;flex-direction:column;padding:3px",
      "display:flex;flex-wrap:wrap;align-items:baseline",
      "display:grid;grid-template-columns:auto 1fr;gap:2px",
      "display:grid;grid-template-columns:repeat(3, minmax(0, 1fr))",
      "display:inline-block;padding:2px",
      "width:60px;height:40px;overflow:hidden",
      "flex:1;min-width:0",
      "position:relative;padding:4px",
      "position:absolute;top:0;right:0",
      "margin:5px 0",
      "display:none",
      "width:50%",
      "display:inline-flex;align-items:center;gap:2px",
      "display:flex;flex-direction:column;height:200px;overflow:auto",
      "display:flex;align-items:center;height:32px;flex-shrink:0;padding:0 4px",
      "height:24px",
      "flex:1;min-height:0",
      "position:absolute;inset:0;margin:auto;width:50px;height:20px",
      "display:grid;grid-template-columns:repeat(auto-fill, minmax(60px, 1fr));gap:4px",
      "align-self:baseline;padding-top:3px",
      "width:100px;height:30px",
      "display:flex;flex-direction:column;align-items:flex-start",
      "position:relative;height:60px;overflow:auto",
      "position:absolute;left:100%;top:50%;width:30px;height:30px",
      "position:fixed;bottom:0;left:10%;width:40%",
  };
  static const char* kWords[] = {"a", "lorem ipsum", "dolor sit amet", "x y z w", "consectetur", "", "aaaa", "bbbb"};
  Rng rng;
  rng.state = 7;
  for (u32 round = 0; round < (IW_DEBUG ? 16u : 150u); round++) {
    TestTree t;
    const Style* styles[IW_COUNT(kStyles)];
    for (u32 i = 0; i < IW_COUNT(kStyles); i++) styles[i] = t.el(cstr(kStyles[i]))->style;
    Element* root = t.node("position:relative;width:400px");
    Array<Element*> boxes, texts;
    boxes.push(root);
    for (u32 i = 0; i < 60; i++) {
      Element* parent = boxes[rng.below(boxes.len)];
      if (rng.below(3) == 0) {
        Element* tx = t.text("", kWords[rng.below(IW_COUNT(kWords))]);
        append_child(parent, tx);
        texts.push(tx);
      } else {
        Element* b = t.el("");
        b->style = styles[rng.below(IW_COUNT(kStyles))];
        append_child(parent, b);
        boxes.push(b);
      }
    }
    f32 vw = 800, vh = 600;
    t.run(root, vw, vh);
    Array<Rect> before;
    for (u32 step = 0; step < 50; step++) {
      clear_paint(root);
      before.clear();
      for (Element* e : t.all) before.push(e->rect);
      u32 kind = rng.below(6);
      if (kind == 0 && texts.len) {
        Element* tx = texts[rng.below(texts.len)];
        tx->text = cstr(kWords[rng.below(IW_COUNT(kWords))]);
        mark_dirty(tx, DirtyLayout);
      } else if (kind == 1 && boxes.len > 1) {
        Element* b = boxes[1 + rng.below(boxes.len - 1)];
        b->style = styles[rng.below(IW_COUNT(kStyles))];
        mark_dirty(b, DirtyLayout);
      } else if (kind == 2) {
        Element* parent = boxes[rng.below(boxes.len)];
        Element* tx = t.text("", kWords[rng.below(IW_COUNT(kWords))]);
        append_child(parent, tx);
        texts.push(tx);
        mark_dirty(parent, DirtyLayout);
      } else if (kind == 3 && texts.len) {
        u32 i = rng.below(texts.len);
        Element* tx = texts[i];
        if (tx->parent) {
          Element* p = tx->parent;
          remove_child(tx);
          mark_dirty(p, DirtyLayout);
        }
        texts.remove_swap(i);
      } else if (kind == 4 && boxes.len > 2) {
        // Moves a subtree (not into itself): only the two parents are marked, the moved subtree
        // keeps its caches.
        Element* b = boxes[1 + rng.below(boxes.len - 1)];
        Element* to = boxes[rng.below(boxes.len)];
        Element* at = to->first;
        for (u32 n = rng.below(to->child_count + 1); at && n; n--) at = at->next;
        bool inside = false;
        for (Element* p = to; p; p = p->parent) inside |= p == b;
        if (!inside && at != b) {
          Element* from = b->parent;
          remove_child(b);
          mark_dirty(from, DirtyLayout);
          insert_child(to, b, at);
          mark_dirty(to, DirtyLayout);
        }
      } else {
        if (rng.below(2)) vw = vw == 800 ? 640 : 800;
        else vh = vh == 600 ? 500 : 600;
      }
      t.run(root, vw, vh);
      Snapshot inc;
      inc.take(root);
      layout_invalidate(root);
      t.run(root, vw, vh);
      Snapshot full;
      full.take(root);
      REQUIRE_EQ(inc.rects.len, full.rects.len);
      for (u32 i = 0; i < full.rects.len; i++) {
        if (!(inc.rects[i] == full.rects[i]) || inc.baselines[i] != full.baselines[i] || !(inc.scroll[i] == full.scroll[i])) {
          ::iw::test::fail(__FILE__, __LINE__,
                           "round %u step %u (mutation %u): element %u incremental [%g %g %g %g] baseline %g scroll (%g, %g), "
                           "full [%g %g %g %g] baseline %g scroll (%g, %g)",
                           round, step, kind, i, (f64)inc.rects[i].x0, (f64)inc.rects[i].y0, (f64)inc.rects[i].x1,
                           (f64)inc.rects[i].y1, (f64)inc.baselines[i], (f64)inc.scroll[i].x, (f64)inc.scroll[i].y,
                           (f64)full.rects[i].x0, (f64)full.rects[i].y0, (f64)full.rects[i].x1, (f64)full.rects[i].y1,
                           (f64)full.baselines[i], (f64)full.scroll[i].x, (f64)full.scroll[i].y);
          return;
        }
      }
      // Paint marks: every shown element whose box changed since before the mutation has one.
      for (u32 i = 0; i < before.len; i++) {
        Element* e = t.all[i];
        Element* top = e;
        bool shown = true;
        for (Element* p = e->parent; p; p = p->parent) {
          shown &= p->style->layout.display != Display::None;
          top = p;
        }
        if (shown && top == root && !(before[i] == e->rect) && !(e->dirty & DirtyPaint)) {
          ::iw::test::fail(__FILE__, __LINE__, "round %u step %u (mutation %u): element %u moved without DirtyPaint", round,
                           step, kind, i);
          return;
        }
      }
    }
  }
}

// ------------------------------------------------------------------------------------------
// Benchmarks (printed with their numbers; release builds give the meaningful timings)

#if IW_ASAN
extern "C" int __sanitizer_install_malloc_and_free_hooks(void (*malloc_hook)(const volatile void*, size_t),
                                                         void (*free_hook)(const volatile void*));
// ASan calls this hook on every thread. Layout is synchronous on the calling thread.
static thread_local u64 g_mallocs = 0;
static void count_malloc(const volatile void*, size_t) { g_mallocs++; }
static void count_free(const volatile void*) {}
static u64 mallocs() {
  static bool installed = __sanitizer_install_malloc_and_free_hooks(count_malloc, count_free) != 0;
  (void)installed;
  return g_mallocs;
}
#endif

// An app-shaped tree: sections with a header row and a grid of cards; each card is a flex column
// with an icon row, wrapping text, a fixed-size thumbnail and a footer of buttons.
struct BenchTree {
  TestTree t;
  Element* root = nullptr;
  Array<Element*> titles;      // text leaves without a relayout boundary above them
  Array<Element*> thumb_text;  // text leaves inside fixed-size boxes
  u32 count = 0;

  explicit BenchTree(u32 sections) {
    const char* words[] = {"Revenue", "Active users", "Subscriptions overview", "Sales this month and last", "Conversion"};
    root = t.node("display:flex;flex-direction:column;height:100%;overflow:auto");
    for (u32 s = 0; s < sections; s++) {
      Element* header = t.node("display:flex;align-items:center;justify-content:space-between;gap:8px;padding:8px 16px",
                               t.text("", "Section title"),
                               t.node("display:inline-flex;align-items:center;gap:8px;height:36px;padding:8px 16px",
                                      t.leaf("width:16px;height:16px;flex-shrink:0", Tag::Icon), t.text("", "Action")));
      Element* grid = t.node("display:grid;grid-template-columns:repeat(4, minmax(0, 1fr));gap:16px;padding:16px");
      for (u32 c = 0; c < 22; c++) {
        Element* title = t.text("", words[(s + c) % IW_COUNT(words)]);
        Element* thumb = t.text("", "42");
        titles.push(title);
        thumb_text.push(thumb);
        Element* card = t.node(
            "display:flex;flex-direction:column;gap:8px;padding:16px;border:1px solid",
            t.node("display:flex;align-items:center;gap:8px", t.leaf("width:16px;height:16px", Tag::Icon), title),
            t.text("", "Some longer description text that wraps over a couple of lines in a card"),
            t.node("width:64px;height:32px;overflow:hidden", thumb),
            t.node("display:flex;justify-content:flex-end;gap:8px",
                   t.node("display:inline-flex;align-items:center;height:32px;padding:0 12px", t.text("", "Cancel")),
                   t.node("display:inline-flex;align-items:center;height:32px;padding:0 12px", t.text("", "Save"))));
        append_child(grid, card);
      }
      append_child(root, t.node("display:block", header, grid));
    }
    count = t.all.len;
  }
};

static f64 median_ms(f64* v, u32 n) {
  for (u32 i = 1; i < n; i++)
    for (u32 j = i; j > 0 && v[j - 1] > v[j]; j--) swap(v[j - 1], v[j]);
  return v[n / 2];
}

TEST(ui_layout_bench) {
  BenchTree b(37);
  TestTree& t = b.t;
  constexpr u32 kRuns = IW_DEBUG ? 3 : 31;
  f64 times[kRuns];
  // Cold: first layout, caches allocated.
  u64 t0 = time_ns();
  t.run(b.root, 1280, 800);
  f64 cold = ms_since(t0);
  LayoutStats cold_stats = t.stats;
  // Warm up (CPU clocks, caches) so the steady-state numbers are comparable between runs.
  for (u32 i = 0; i < (IW_DEBUG ? 1u : 40u); i++) {
    layout_invalidate(b.root);
    t.run(b.root, i % 2 ? 1280.0f : 1100.0f, 800);
  }
  // Full relayout: every element dirty, caches allocated.
  LayoutStats full_stats;
  for (u32 i = 0; i < kRuns; i++) {
    layout_invalidate(b.root);
    t.stats = {};
    t0 = time_ns();
    t.run(b.root, 1280, 800);
    times[i] = ms_since(t0);
    full_stats = t.stats;
  }
  f64 full = median_ms(times, kRuns);
  // Paint clears the paint bits layout leaves between frames (outside the timings below).
  clear_paint(b.root);
  // Nothing changed.
  t.stats = {};
  for (u32 i = 0; i < kRuns; i++) {
    t0 = time_ns();
    t.run(b.root, 1280, 800);
    times[i] = ms_since(t0);
  }
  f64 noop = median_ms(times, kRuns);
  EXPECT_EQ(t.stats.runs, 0);
  // One card title changes (no boundary: the card, its grid and the section run again).
  LayoutStats leaf_stats;
  for (u32 i = 0; i < kRuns; i++) {
    Element* title = b.titles[(i * 37) % b.titles.len];
    title->text = i % 2 ? cstr("Revenue") : cstr("Monthly recurring revenue");
    mark_dirty(title, DirtyLayout);
    t.stats = {};
    t0 = time_ns();
    t.run(b.root, 1280, 800);
    times[i] = ms_since(t0);
    leaf_stats = t.stats;
    clear_paint(b.root);
  }
  f64 leaf = median_ms(times, kRuns);
  // Text inside a fixed-size box: the box is a relayout boundary.
  LayoutStats bound_stats;
  for (u32 i = 0; i < kRuns; i++) {
    Element* tx = b.thumb_text[(i * 53) % b.thumb_text.len];
    tx->text = i % 2 ? cstr("42") : cstr("1234");
    mark_dirty(tx, DirtyLayout);
    t.stats = {};
    t0 = time_ns();
    t.run(b.root, 1280, 800);
    times[i] = ms_since(t0);
    bound_stats = t.stats;
    clear_paint(b.root);
  }
  f64 bound = median_ms(times, kRuns);
  // Window resize.
  for (u32 i = 0; i < kRuns; i++) {
    t0 = time_ns();
    t.run(b.root, i % 2 ? 1280.0f : 1100.0f, 800);
    times[i] = ms_since(t0);
  }
  f64 resize = median_ms(times, kRuns);
  // Every width the loop below uses once: an element first measured with a second key allocates
  // its LayoutCacheExt then (once, like its cache).
  t.run(b.root, 1000, 800);
  t.run(b.root, 1280, 800);
  // Steady state allocations: relayouts after warm-up allocate nothing.
  u64 caches0 = t.stats.caches;
  u64 allocs0 = heap_alloc_count();
#if IW_ASAN
  u64 m0 = mallocs();
#endif
  for (u32 i = 0; i < 4; i++) {
    Element* title = b.titles[(i * 11) % b.titles.len];
    title->text = i % 2 ? cstr("Revenue") : cstr("Conversion rate");
    mark_dirty(title, DirtyLayout);
    t.run(b.root, 1280, 800);
    layout_invalidate(b.root);
    t.run(b.root, i % 2 ? 1280.0f : 1000.0f, 800);
  }
#if IW_ASAN
  u64 heap = mallocs() - m0;
  EXPECT_EQ(heap, 0);
#endif
  EXPECT_EQ(t.stats.caches, caches0);
  EXPECT_EQ(heap_alloc_count(), allocs0);

  f64 hit = (f64)full_stats.intrinsic_hits / (f64)max<u64>(1, full_stats.intrinsic_hits + full_stats.intrinsic_misses);
  printf("  layout bench (%s, %u elements):\n", IW_DEBUG ? "debug, ASan" : "release", b.count);
  printf("    cold first layout  %8.3f ms  (%llu runs, %llu caches allocated)\n", cold, (unsigned long long)cold_stats.runs,
         (unsigned long long)cold_stats.caches);
  printf("    full relayout      %8.3f ms  (%llu runs, %llu visits, %llu text measures)\n", full,
         (unsigned long long)full_stats.runs, (unsigned long long)full_stats.visits, (unsigned long long)full_stats.text_measures);
  printf("    nothing dirty      %8.3f ms\n", noop);
  printf("    one title changed  %8.3f ms  (%llu runs, %llu visits)\n", leaf, (unsigned long long)leaf_stats.runs,
         (unsigned long long)leaf_stats.visits);
  printf("    text in fixed box  %8.3f ms  (%llu runs, %llu visits)\n", bound, (unsigned long long)bound_stats.runs,
         (unsigned long long)bound_stats.visits);
  printf("    viewport resize    %8.3f ms\n", resize);
  printf("    intrinsic width cache: %.1f%% hits (%llu hits, %llu misses) in a full relayout\n", hit * 100,
         (unsigned long long)full_stats.intrinsic_hits, (unsigned long long)full_stats.intrinsic_misses);
#if IW_ASAN
  printf("    steady state heap allocations: %llu (malloc hooks), caches allocated: %llu\n", (unsigned long long)heap,
         (unsigned long long)(t.stats.caches - caches0));
#else
  printf("    steady state caches allocated: %llu (heap counted by malloc hooks in ASan builds)\n",
         (unsigned long long)(t.stats.caches - caches0));
#endif
  EXPECT(b.count >= 10000);
  EXPECT(bound_stats.runs <= 3);
  EXPECT(leaf_stats.visits < 400);  // the chain to the root and its siblings (22 cards, 37 sections)
}

// A long list in a scroll container: one row's text changes per frame. Paint clears the paint bits
// layout leaves between frames (outside the timing), as in the frame pipeline. `groups` > 1 nests
// the rows in that many groups (10k rows as 100 x 100), which bounds the children of any element.
static f64 list_bench(u32 rows, u32 groups, LayoutStats* st) {
  TestTree t;
  Element* list = t.node("display:flex;flex-direction:column;gap:4px;padding:8px;flex:1;min-width:0;overflow:auto");
  Array<Element*> labels;
  Element* group = list;
  for (u32 i = 0; i < rows; i++) {
    if (groups > 1 && i % (rows / groups) == 0) {
      group = t.node("display:flex;flex-direction:column;gap:4px;flex-shrink:0");
      append_child(list, group);
    }
    Element* label = t.text("", "Row label text");
    labels.push(label);
    append_child(group, t.node("display:flex;align-items:center;gap:8px;height:32px;padding:0 8px;flex-shrink:0",
                               t.leaf("width:16px;height:16px", Tag::Icon), label));
  }
  Element* root = t.node("display:flex;height:100%", t.node("width:240px"), list);
  t.run(root, 1280, 800);
  clear_paint(root);
  constexpr u32 kRuns = IW_DEBUG ? 3 : 31;
  f64 times[kRuns];
  for (u32 i = 0; i <= kRuns; i++) {  // the first frame is a warm-up
    Element* label = labels[(i * 97) % labels.len];
    label->text = i % 2 ? cstr("Row label text") : cstr("Another row label");
    mark_dirty(label, DirtyLayout);
    t.stats = {};
    u64 t0 = time_ns();
    t.run(root, 1280, 800);
    if (i) times[i - 1] = ms_since(t0);
    *st = t.stats;
    clear_paint(root);
  }
  return median_ms(times, kRuns);
}

TEST(ui_layout_bench_list) {
  LayoutStats flat, grouped;
  f64 flat_ms = list_bench(10000, 1, &flat), grouped_ms = list_bench(10000, 100, &grouped);
  printf("  list bench: one of 10k rows changes  %8.4f ms flat (%llu runs, %llu visits), %8.4f ms in 100 groups (%llu runs, %llu visits)\n",
         flat_ms, (unsigned long long)flat.runs, (unsigned long long)flat.visits, grouped_ms,
         (unsigned long long)grouped.runs, (unsigned long long)grouped.visits);
  EXPECT(flat.visits < 10);  // the row is sized from outside: its siblings are not visited
}

TEST(ui_layout_text_in_flex_items) {
  TestTree t;
  // A button: inline-flex, centered icon and label.
  Element* icon = t.leaf("width:16px;height:16px", Tag::Icon);
  Element* label = t.text("", "Save");
  Element* button = t.node("display:inline-flex;align-items:center;gap:8px;height:36px;padding:0 16px", icon, label);
  Element* root = t.node("", button);
  t.run(root);
  EXPECT_EQ(button->rect, R(0, 0, 88, 36));
  EXPECT_EQ(icon->rect, R(16, 10, 16, 16));
  EXPECT_EQ(label->rect, R(40, 8, 32, 20));
  EXPECT_EQ(button->baseline, 26);  // the first item has no baseline: its bottom edge
  EXPECT_EQ(root->rect.h(), 36);
  // A shrinking text item wraps at its flexed width (its automatic minimum is its longest word).
  TestTree u;
  Element* tx = u.text("flex:1", "hello wonderful world");
  Element* row = u.node("display:flex;width:100px", tx);
  u.run(u.node("", row));
  EXPECT_EQ(tx->rect, R(0, 0, 100, 60));
  TestTree v;
  Element* tx2 = v.text("", "hello wonderful world");
  Element* row2 = v.node("display:flex;width:50px", tx2);
  v.run(v.node("", row2));
  EXPECT_EQ(tx2->rect.w(), 72);  // "wonderful": it cannot shrink below its min-content width
  TestTree w;
  Element* tx3 = w.text("min-width:0;overflow:hidden", "hello wonderful world");
  Element* row3 = w.node("display:flex;width:50px", tx3);
  w.run(w.node("", row3));
  EXPECT_EQ(tx3->rect.w(), 50);
}

TEST(ui_layout_text_runs_in_lines) {
  TestTree t;
  // Text, an inline-block and text on one line, aligned on the baseline.
  Element* a = t.text("", "aaa bbb");
  Element* ib = t.node("display:inline-block;width:50px;height:30px");
  Element* c = t.text("", "ccc");
  Element* p = t.node("width:200px", a, ib, c);
  t.run(t.node("", p));
  EXPECT_EQ(a->rect, R(0, 15, 56, 20));
  EXPECT_EQ(ib->rect, R(56, 0, 50, 30));
  EXPECT_EQ(c->rect, R(106, 15, 24, 20));
  EXPECT_EQ(p->rect.h(), 35);
  EXPECT_EQ(p->baseline, 30);
  // A text run that wraps ends its line.
  TestTree u;
  Element* long_text = u.text("", "aaaa bbbb cccc");
  Element* after = u.node("display:inline-block;width:20px;height:10px");
  Element* q = u.node("width:100px", long_text, after);
  u.run(u.node("", q));
  EXPECT_EQ(long_text->rect, R(0, 0, 72, 40));
  EXPECT_EQ(after->rect, R(0, 40, 20, 10));
  // Inline elements: their edges (padding) around their content, children relative to them.
  TestTree v;
  Element* inner = v.text("", "abc");
  Element* span = v.span("padding:0 4px", inner);
  Element* line = v.node("width:300px", v.text("", "x"), span);
  v.run(v.node("", line));
  EXPECT_EQ(span->rect, R(8, 15, 32, 0));  // no font metrics: an empty content area on the baseline
  EXPECT_EQ(inner->rect, R(4, -15, 24, 20));
  // No wrapping.
  TestTree w;
  Element* nw = w.text("white-space:nowrap", "aaa bbb ccc");
  Element* box = w.node("width:50px;white-space:nowrap", nw);
  w.run(w.node("", box));
  EXPECT_EQ(nw->rect, R(0, 0, 88, 20));
}

TEST(ui_layout_ifc_zero_width_empty_chip_empty) {
  TestTree t;
  Element* e0 = t.text("", "");
  Element* chip = t.node("display:inline-block;width:300px;height:30px");
  Element* e1 = t.text("", "");
  Element* p = t.node("width:200px", e0, chip, e1);
  t.run(t.node("", p));
  EXPECT_EQ(e0->rect, R(0, 30, 0, 0));
  EXPECT_EQ(chip->rect, R(0, 0, 300, 30));
  EXPECT_EQ(e1->rect, R(300, 30, 0, 0));
  EXPECT_EQ(p->rect, R(0, 0, 200, 30));
}

TEST(ui_layout_ifc_zero_width_empty_chip) {
  TestTree t;
  Element* e0 = t.text("", "");
  Element* chip = t.node("display:inline-block;width:300px;height:30px");
  Element* p = t.node("width:200px", e0, chip);
  t.run(t.node("", p));
  EXPECT_EQ(e0->rect, R(0, 30, 0, 0));
  EXPECT_EQ(chip->rect, R(0, 0, 300, 30));
  EXPECT_EQ(p->rect, R(0, 0, 200, 30));
}

TEST(ui_layout_ifc_zero_width_chip_empty) {
  TestTree t;
  Element* chip = t.node("display:inline-block;width:300px;height:30px");
  Element* e1 = t.text("", "");
  Element* p = t.node("width:200px", chip, e1);
  t.run(t.node("", p));
  EXPECT_EQ(chip->rect, R(0, 0, 300, 30));
  EXPECT_EQ(e1->rect, R(300, 30, 0, 0));
  EXPECT_EQ(p->rect, R(0, 0, 200, 30));
}

TEST(ui_layout_ifc_zero_width_text_empty_chip_empty) {
  TestTree t;
  Element* abc = t.text("", "abc");
  Element* e0 = t.text("", "");
  Element* chip = t.node("display:inline-block;width:300px;height:30px");
  Element* e1 = t.text("", "");
  Element* p = t.node("width:200px", abc, e0, chip, e1);
  t.run(t.node("", p));
  EXPECT_EQ(abc->rect, R(0, 0, 24, 20));
  EXPECT_EQ(e0->rect, R(24, 15, 0, 0));
  EXPECT_EQ(chip->rect, R(0, 20, 300, 30));
  EXPECT_EQ(e1->rect, R(300, 50, 0, 0));
  EXPECT_EQ(p->rect, R(0, 0, 200, 50));
}

TEST(ui_layout_ifc_zero_width_chip_empty_box) {
  TestTree t;
  Element* chip = t.node("display:inline-block;width:300px;height:30px");
  Element* e0 = t.text("", "");
  Element* box = t.node("display:inline-block;width:50px;height:30px");
  Element* p = t.node("width:200px", chip, e0, box);
  t.run(t.node("", p));
  EXPECT_EQ(chip->rect, R(0, 0, 300, 30));
  EXPECT_EQ(e0->rect, R(300, 30, 0, 0));
  EXPECT_EQ(box->rect, R(0, 30, 50, 30));
  EXPECT_EQ(p->rect, R(0, 0, 200, 60));
}

TEST(ui_layout_ifc_zero_width_padded_span) {
  TestTree t;
  Element* chip = t.node("display:inline-block;width:300px;height:30px");
  Element* inner = t.text("", "");
  Element* span = t.span("padding:0 4px", inner);
  Element* p = t.node("width:200px", chip, span);
  t.run(t.node("", p));
  EXPECT_EQ(chip->rect, R(0, 0, 300, 30));
  EXPECT_EQ(span->rect, R(0, 30, 8, 0));
  EXPECT_EQ(inner->rect, R(4, 0, 0, 0));
  EXPECT_EQ(p->rect, R(0, 0, 200, 30));
  // A leading padded span with an empty run adds width and still lets the chip break.
  TestTree u;
  Element* inner2 = u.text("", "");
  Element* span2 = u.span("padding:0 4px", inner2);
  Element* chip2 = u.node("display:inline-block;width:300px;height:30px");
  Element* q = u.node("width:200px", span2, chip2);
  u.run(u.node("", q));
  EXPECT_EQ(span2->rect, R(0, 0, 8, 0));
  EXPECT_EQ(inner2->rect, R(4, 0, 0, 0));
  EXPECT_EQ(chip2->rect, R(0, 0, 300, 30));
  EXPECT_EQ(q->rect, R(0, 0, 200, 30));
}

TEST(ui_layout_ifc_zero_width_empty_chip_empty_metrics) {
  TestTree t;
  t.metrics = true;
  Element* e0 = t.text("", "");
  Element* chip = t.node("display:inline-block;width:300px;height:30px");
  Element* e1 = t.text("", "");
  Element* p = t.node("width:200px", e0, chip, e1);
  t.run(t.node("", p));
  EXPECT_EQ(e0->rect, R(0, 30, 0, 0));
  EXPECT_EQ(chip->rect, R(0, 0, 300, 30));
  EXPECT_EQ(e1->rect, R(300, 30, 0, 0));
  EXPECT_NEAR(p->rect.h(), 35.2, 0.001);
}

TEST(ui_layout_ifc_zero_width_wrapped_then_empty) {
  const char* prose = "aaaa aaaa aaaa aaaa aaaa aaaa aaaa aaaa aaaa aaaa";
  for (int m = 0; m < 2; m++) {
    TestTree t;
    t.metrics = m != 0;
    Element* txt = t.text("", prose);
    Element* empty = t.text("", "");
    Element* p = t.node("width:200px", txt, empty);
    Element* base = t.node("width:200px", t.text("", prose));
    t.run(t.node("", p, base));
    EXPECT_EQ(txt->rect, R(0, 0, 192, 40));
    EXPECT_EQ(empty->rect, R(192, 15, 0, 0));
    EXPECT_EQ(p->rect, R(0, 0, 200, 40));
    EXPECT_EQ(p->rect.h(), base->rect.h());
  }
}

TEST(ui_layout_ifc_zero_width_wrapped_empty_chip) {
  TestTree t;
  // Wraps to 136x40 so 136 + 50 <= 200: the chip only breaks if the pending forced break moves to it.
  Element* txt = t.text("", "aaaaaaaa aaaaaaaa aaaaaaaa");
  Element* empty = t.text("", "");
  Element* chip = t.node("display:inline-block;width:50px;height:30px");
  Element* p = t.node("width:200px", txt, empty, chip);
  t.run(t.node("", p));
  EXPECT_EQ(txt->rect, R(0, 0, 136, 40));
  EXPECT_EQ(empty->rect, R(136, 15, 0, 0));
  EXPECT_EQ(chip->rect, R(0, 40, 50, 30));
  EXPECT_EQ(p->rect, R(0, 0, 200, 70));
}

TEST(ui_layout_font_metrics_strut) {
  TestTree t;
  t.metrics = true;  // ascent 0.8em, descent 0.2em: 12.8 + 3.2 with 2 px half-leading in a 20 px line
  Element* ib = t.node("display:inline-block;width:10px;height:10px");
  Element* p = t.node("width:100px", ib);
  t.run(t.node("", p));
  EXPECT_NEAR(ib->rect.y0, 4.8, 0.001);
  EXPECT_NEAR(p->rect.h(), 20, 0.001);
  // Inline elements get their font's content area around the baseline.
  TestTree u;
  u.metrics = true;
  Element* span = u.span("padding:2px", u.node("display:inline-block;width:10px;height:10px"));
  Element* q = u.node("width:100px", span);
  u.run(u.node("", q));
  EXPECT_NEAR(span->rect.y0, 14.8 - 12.8 - 2, 0.001);
  EXPECT_NEAR(span->rect.h(), 16 + 4, 0.001);
}

TEST(ui_layout_replaced_elements) {
  TestTree t;
  t.natural = [](Element* e) -> V2 { return e->tag == Tag::Img ? V2{200, 100} : V2{}; };
  Element* icon = t.leaf("", Tag::Icon);
  Element* small = t.leaf("width:16px", Tag::Icon);
  Element* img = t.leaf("width:100px", Tag::Img);
  Element* img_natural = t.leaf("", Tag::Img);
  Element* input = t.leaf("padding:4px 12px;border:1px solid", Tag::Input);
  Element* root = t.node("width:400px", icon, small, img, img_natural, input);
  t.run(root);
  EXPECT_EQ(icon->rect, R(0, 0, 24, 24));
  EXPECT_EQ(small->rect, R(0, 24, 16, 16));
  EXPECT_EQ(img->rect, R(0, 40, 100, 50));
  EXPECT_EQ(img_natural->rect, R(0, 90, 200, 100));
  EXPECT_EQ(input->rect, R(0, 190, 160 + 26, 20 + 10));
  // Icons keep their size in a stretching flex row; field-sizing: content inputs fit their text.
  TestTree u;
  Element* i2 = u.leaf("", Tag::Icon);
  Element* row = u.node("display:flex;height:50px", i2);
  Element* fit = u.leaf("", Tag::Input);
  Style* fs = arena_new<Style>(scratch());
  *fs = *fit->style;
  fs->field_sizing_content = true;
  fit->style = fs;
  fit->text = cstr("hello");
  u.run(u.node("", row, fit));
  EXPECT_EQ(i2->rect, R(0, 0, 24, 24));
  EXPECT_EQ(fit->rect.w(), 40);
}

TEST(ui_layout_baselines) {
  TestTree t;
  Element* a = t.text("", "first");
  Element* col = t.node("display:flex;flex-direction:column;padding-top:7px", a, t.text("", "second"));
  Element* g = t.node("display:grid;grid-template-columns:50px 50px;padding-top:3px", t.node("height:40px"),
                      t.text("", "x"));
  Element* blk = t.node("padding-top:5px", t.node("height:10px"), t.text("", "y"));
  t.run(t.node("", col, g, blk));
  EXPECT_EQ(a->baseline, 15);
  EXPECT_EQ(col->baseline, 22);  // the first item's baseline
  EXPECT_EQ(g->baseline, 43);    // no baseline in the first item: its bottom edge
  EXPECT_EQ(blk->baseline, 30);  // the first line box after the empty block
}

// A list item: display list-item with the given list-style, and a ::marker style (its text style,
// white-space: pre), like the cascade gives it.
static Element* list_item(TestTree& t, const char* css, Element* content = nullptr) {
  Element* li = content ? t.node(css, content) : t.node(css);
  Style* ms = arena_new<Style>(scratch());
  ms->layout.display = Display::Inline;
  ms->text = li->style->text;
  ms->text.white_space = WhiteSpace::Pre;
  PseudoStyles* ps = arena_new<PseudoStyles>(scratch());
  ps->marker = ms;
  li->set_pseudo(ps);
  return li;
}

static Str marker_text(const Element* li) {
  const ListMarker* m = li->list_marker();
  return m && m->shown ? m->box.text : Str();
}

// An ol of n decimal items with one text child each.
static Element* ordered_list(TestTree& t, Element** items, u32 n) {
  Element* ol = t.node("width:200px");
  ol->tag = Tag::Ol;
  for (u32 i = 0; i < n; i++) append_child(ol, items[i] = list_item(t, "display:list-item;list-style-type:decimal", t.text("", "x")));
  return ol;
}

TEST(ui_layout_list_markers) {
  TestTree t;
  t.metrics = true;  // 16 px font: ascent 12.8 (rounded 13), descent 3.2, 20 px lines
  Element* a = list_item(t, "display:list-item;list-style-type:disc", t.text("", "Hello"));
  Element* b = list_item(t, "display:list-item;list-style-type:decimal", t.text("", "World"));
  Element* c = list_item(t, "display:list-item;list-style-type:disc;list-style-position:inside", t.text("", "Hi"));
  Element* d = list_item(t, "display:list-item;list-style-type:none", t.text("", "None"));
  Element* hello = a->first;
  t.run(t.node("width:200px;padding-left:40px", a, b, c, d));
  // Outside disc: (13 * 2/3 + 1) / 2 + 2 = 6 px wide, 8 + 8 px before the item, on its baseline (15).
  REQUIRE(a->list_marker() && a->list_marker()->shown);
  EXPECT(marker_text(a) == "\xE2\x80\xA2 ");
  EXPECT_EQ(a->list_marker()->shape, MarkerShape::Disc);
  EXPECT_NEAR(a->list_marker()->box.rect.x0, -16, 0.001);
  EXPECT_NEAR(a->list_marker()->box.rect.y0, 15 - 14.8, 0.001);
  EXPECT_NEAR(a->list_marker()->box.rect.w(), 6, 0.001);
  EXPECT_NEAR(a->list_marker()->symbol.x0, 1, 0.001);
  EXPECT_NEAR(a->list_marker()->symbol.y0, 2 + 7, 0.001);  // the text's top (14.8 - 12.8) + 3 * (13 - 8) / 2
  EXPECT_NEAR(a->list_marker()->symbol.w(), 4, 0.001);
  EXPECT_EQ(hello->rect.x0, 0);  // outside markers take no space
  // Outside decimal: a text marker that ends at the item's start edge.
  EXPECT(marker_text(b) == "2. ");
  EXPECT_EQ(b->list_marker()->shape, MarkerShape::None);
  EXPECT_NEAR(b->list_marker()->box.rect.x1, 0, 0.001);
  EXPECT(b->list_marker()->box.rect.w() > 0);
  // Inside disc: the first box of the line (6 px, margins -1 and 1em), the text after it.
  EXPECT_NEAR(c->list_marker()->box.rect.x0, -1, 0.001);
  EXPECT_NEAR(c->first->rect.x0, -1 + 6 + 16, 0.001);
  EXPECT(marker_text(d).empty());
  EXPECT(!d->list_marker());  // none shown, none allocated
  EXPECT_EQ(t.stats.markers, 3u);
}

TEST(ui_layout_list_numbering) {
  TestTree t;
  Element* items[4];
  Element* ol = ordered_list(t, items, 4);
  t.run(t.node("", ol));
  EXPECT(marker_text(items[0]) == "1. " && marker_text(items[3]) == "4. ");
  // start, reversed and value attributes.
  Attr start[] = {{"start", "7"}};
  ol->set_attrs({start, 1});
  Attr value[] = {{"value", "20"}};
  items[2]->set_attrs({value, 1});
  mark_dirty(ol, DirtyLayout);
  t.run(ol->parent);
  EXPECT(marker_text(items[0]) == "7. " && marker_text(items[1]) == "8. ");
  EXPECT(marker_text(items[2]) == "20. " && marker_text(items[3]) == "21. ");
  Attr rev[] = {{"reversed", ""}};
  ol->set_attrs({rev, 1});
  items[2]->set_attrs({});
  mark_dirty(ol, DirtyLayout);
  t.run(ol->parent);
  EXPECT(marker_text(items[0]) == "4. " && marker_text(items[3]) == "1. ");
  // An item inserted first renumbers the others.
  Element* first = list_item(t, "display:list-item;list-style-type:decimal", t.text("", "x"));
  ol->set_attrs({});
  insert_child(ol, first, items[0]);
  mark_dirty(ol, DirtyLayout);
  t.run(ol->parent);
  EXPECT(marker_text(first) == "1. " && marker_text(items[0]) == "2. " && marker_text(items[3]) == "5. ");
}

// <ol start="3" reversed><li>a<li>b<li>c</ol> counts down from 3.
TEST(ui_layout_list_start_reversed) {
  TestTree t;
  Element* items[3];
  Element* ol = ordered_list(t, items, 3);
  Attr attrs[] = {{"start", "3"}, {"reversed", ""}};
  ol->set_attrs({attrs, 2});
  t.run(t.node("", ol));
  EXPECT(marker_text(items[0]) == "3. ");
  EXPECT(marker_text(items[1]) == "2. ");
  EXPECT(marker_text(items[2]) == "1. ");
}

TEST(ui_layout_list_counter_styles) {
  struct {
    const char* css;
    i32 n;
    const char* text;
  } cases[] = {{"list-style-type:disc", 5, "\xE2\x80\xA2 "},          {"list-style-type:circle", 3, "\xE2\x97\xA6 "},
               {"list-style-type:square", 2, "\xE2\x96\xAA "},        {"list-style-type:decimal", 42, "42. "},
               {"list-style-type:decimal", -3, "-3. "},               {"list-style-type:lower-alpha", 1, "a. "},
               {"list-style-type:lower-alpha", 28, "ab. "},           {"list-style-type:lower-alpha", 0, "0. "},
               {"list-style-type:upper-alpha", 26, "Z. "},            {"list-style-type:upper-roman", 4, "IV. "},
               {"list-style-type:upper-roman", 1994, "MCMXCIV. "},    {"list-style-type:upper-roman", 4000, "4000. "},
               {"list-style-type:lower-roman", 9, "ix. "},            {"list-style-type:decimal-leading-zero", 7, "07. "}};
  for (auto& k : cases) {
    TestTree u;
    String css;
    css.appendf("display:list-item;%s", k.css);
    Element* li = list_item(u, (const char*)css.c_str(), u.text("", "x"));
    String num;
    num.appendf("%d", k.n);
    Attr v[] = {{"value", num.str()}};
    li->set_attrs({v, 1});
    u.run(u.node("", li));
    Str got = marker_text(li);
    EXPECTF(got == cstr(k.text), "%s %d: '%.*s'", k.css, k.n, (int)got.len(), got.ptr);
  }
  // Shapes: disc, circle and square paint as shapes, counters as text.
  TestTree t;
  Element* disc = list_item(t, "display:list-item;list-style-type:disc", t.text("", "x"));
  Element* circle = list_item(t, "display:list-item;list-style-type:circle", t.text("", "x"));
  Element* square = list_item(t, "display:list-item;list-style-type:square", t.text("", "x"));
  Element* roman = list_item(t, "display:list-item;list-style-type:upper-roman", t.text("", "x"));
  t.run(t.node("", disc, circle, square, roman));
  EXPECT_EQ(disc->list_marker()->shape, MarkerShape::Disc);
  EXPECT_EQ(circle->list_marker()->shape, MarkerShape::Circle);
  EXPECT_EQ(square->list_marker()->shape, MarkerShape::Square);
  EXPECT_EQ(roman->list_marker()->shape, MarkerShape::None);
  EXPECT(marker_text(roman) == "IV. ");
}

// A list nested in an item numbers its own items; the outer numbering skips over it.
TEST(ui_layout_list_nested) {
  TestTree t;
  Element* inner[2];
  Element* in_ol = ordered_list(t, inner, 2);
  Attr start[] = {{"start", "10"}};
  in_ol->set_attrs({start, 1});
  Element* outer[3];
  outer[0] = list_item(t, "display:list-item;list-style-type:decimal", t.text("", "a"));
  outer[1] = list_item(t, "display:list-item;list-style-type:decimal", in_ol);
  outer[2] = list_item(t, "display:list-item;list-style-type:lower-alpha", t.text("", "c"));
  Element* ol = t.node("width:300px", outer[0], outer[1], outer[2]);
  ol->tag = Tag::Ol;
  t.run(t.node("", ol));
  EXPECT(marker_text(outer[0]) == "1. " && marker_text(outer[1]) == "2. " && marker_text(outer[2]) == "c. ");
  EXPECT(marker_text(inner[0]) == "10. " && marker_text(inner[1]) == "11. ");
  // The inner list starts with a block, so the outside marker of its item sits at the item's top.
  EXPECT_NEAR(outer[1]->list_marker()->box.rect.x1, 0, 0.001);
}

TEST(ui_layout_list_marker_rtl_and_changes) {
  TestTree t;
  t.metrics = true;
  Element* li = list_item(t, "display:list-item;list-style-type:disc", t.text("", "x"));
  StyleScope rtl;
  rtl.rtl = true;
  li->style_scope = &rtl;
  Element* root = t.node("width:200px", li);
  t.run(root);
  // Right to left: the marker on the right, 16 px after the item's border box.
  EXPECT_NEAR(li->list_marker()->box.rect.x0, 200 + 16 - 6, 0.001);
  // Hidden markers stay allocated but are not shown; the item repaints.
  li->dirty = 0;
  li->set_pseudo(nullptr);
  mark_dirty(li, DirtyLayout);
  t.run(root);
  EXPECT(li->list_marker() && !li->list_marker()->shown);
  EXPECT(li->dirty & DirtyPaint);
}

// Plain blocks (no list items) take the fast path: no numbering, no marker boxes.
TEST(ui_layout_list_fast_path) {
  TestTree t;
  Element* root = t.node("width:300px");
  for (u32 i = 0; i < 50; i++) append_child(root, t.node("", t.text("", "plain text")));
  t.run(root);
  EXPECT_EQ(t.stats.markers, 0u);
  EXPECT_EQ(t.stats.list_numberings, 0u);
  EXPECT_EQ(t.stats.list_item_scans, 0u);
  EXPECT(!root->first->list_marker());
  // One list item among them: one numbering (its parent) and one marker.
  append_child(root, list_item(t, "display:list-item;list-style-type:disc", t.text("", "x")));
  mark_dirty(root, DirtyLayout);
  t.run(root);
  EXPECT_EQ(t.stats.markers, 1u);
  EXPECT_EQ(t.stats.list_numberings, 1u);
}

// Numbering is linear in the list's length: the parent numbers every item and creates the markers
// in one pass. Example: 2000 items in <ol reversed> visit about 2 * 2000 children, not 2000^2.
TEST(ui_layout_list_numbering_linear) {
  TestTree t;
  constexpr u32 n = 2000;
  Element* ol = t.node("width:200px");
  ol->tag = Tag::Ol;
  Attr rev[] = {{"reversed", ""}};
  ol->set_attrs({rev, 1});
  for (u32 i = 0; i < n; i++)
    append_child(ol, list_item(t, "display:list-item;list-style-type:none", t.text("", "x")));
  Element* root = t.node("", ol);
  t.run(root);
  EXPECT(!ol->first->list_marker());
  EXPECT(t.stats.list_item_scans <= 4 * n);
  // list-none to decimal on every item (a class change on the ol): one numbering pass again.
  const Style* plain = ol->first->style;
  Style* dec = arena_new<Style>(scratch());
  *dec = *plain;
  dec->text.list_type = ListStyleType::Decimal;
  for (Element* li = ol->first; li; li = li->next) {
    li->style = dec;
    mark_dirty(li, DirtyLayout);
  }
  t.run(root);
  EXPECT_EQ(t.stats.markers, (u64)n);
  EXPECTF(t.stats.list_item_scans <= 4 * n, "scans %llu", (unsigned long long)t.stats.list_item_scans);
  EXPECT_EQ(marker_text(ol->first), "2000. ");
  EXPECT_EQ(marker_text(ol->last), "1. ");
}

// @@TESTS@@
}  // namespace iw::ui::layout_test
