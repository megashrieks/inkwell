#include "test.h"
#include "screen_error_count.h"
#include "../apps/gallery/gallery_app.h"
#include "ui/testing.h"
#include "ui/text_input.h"
#include "text/text_layout.h"
#include <string.h>

namespace iw::ui::test_text_centering {
using testing::Role;
using testing::Screen;

static void fail_screen(const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); }

// The caller checks this result and supplies context for a centering failure.
[[nodiscard]] static bool check_center(Screen& s, Element* e, f32 tolerance) {
  test::ScreenErrorCount errors(s);
  bool centered = s.expect_text_centered(e, tolerance);
  EXPECT_EQ(errors.count, centered ? 0u : 1u);
  return centered;
}

static void check_label_fixture(Screen& s, Str button_classes) {
  s.mount(+[](const Str& classes) {
    return div("",el(Tag::Button,classes,"Python"),
                  div("flex h-10 items-start text-xs",txt("","High")),
                  el(Tag::Button,"size-8",icon("size-4",icons::Copy)));
  }, button_classes);
  auto* button=s.get_by_role(Role::Button,"Python");
  REQUIRE(button && button->next && button->next->next);
  EXPECT(s.expect_text_centered(button,1.5f));
  EXPECT(!check_center(s,button->next,1.5f));
  EXPECT(find(s.last_error.str(),"text center")>=0 && find(s.last_error.str(),"content center")>=0);
  EXPECT(!check_center(s,button->next->next,2.f));
  EXPECT(find(s.last_error.str(),"icon-only")>=0);
}

TEST(text_centered_label_geometry_and_diagnostic) {
  Screen s({.viewport={340,240},.scale=1.5f});
  s.on_error = fail_screen;
  check_label_fixture(s, "h-6 px-2 text-xs");
}

TEST(text_centered_label_typo_reaches_teardown) {
  u32 reports = 0;
  {
    Screen s({.viewport={340,240},.scale=1.5f});
    s.on_error = [&reports](const char* msg) {
      if (find(cstr(msg), "unknown classes: text-forground") >= 0) ++reports;
      else fail_screen(msg);
    };
    check_label_fixture(s, "h-6 px-2 text-xs text-forground");
    EXPECT_EQ(reports, 0u);
  }
  EXPECT_EQ(reports, 1u);
}

static bool displayed(const Element* e) {
  return e->style && e->style->layout.display!=Display::None && e->style->visibility==Visibility::Visible &&
         e->style->opacity>0;
}
static bool has_label(Element* e) {
  if (!displayed(e)) return false;
  if (e->tag==Tag::Input || (e->tag==Tag::Text && !e->text.empty())) return true;
  for (auto* c=e->first;c;c=c->next)
    if (c->style && c->style->layout.position!=Position::Absolute && c->style->layout.position!=Position::Fixed && has_label(c))
      return true;
  return false;
}
static void audit(Screen& s, Element* e, Str path, u32& checked, u32& icon_only) {
  if (!displayed(e)) return;
  auto slot=find_attr(e,"data-slot");
  Str kind=slot ? slot->value : Str();
  auto role=testing::role_of(e);
  bool chip=kind=="badge" || kind=="palette-chip" || kind=="avatar-badge";
  bool control=e->tag==Tag::Button || e->tag==Tag::Input || role==Role::Button || role==Role::Tab ||
               role==Role::Combobox || role==Role::Textbox || kind=="button" || kind=="otp-input-slot";
  const auto& l=e->style->layout;
  bool fixed=l.height.kind==LenKind::Fixed ||
             (l.min_height.kind==LenKind::Fixed && (l.min_height.px>0 || l.min_height.pct>0));
  if ((chip || (control && e->tag!=Tag::TextArea && (fixed || role==Role::Tab))) && !e->rect.empty()) {
    if (has_label(e)) {
      checked++;
      if (!check_center(s,e,2.f)) {
        String name=testing::accessible_name(e);
        test::fail(__FILE__,__LINE__,"/%.*s [%.*s] '%s': %s",(int)path.len(),path.ptr,(int)kind.len(),kind.ptr,
                   name.c_str(),s.last_error.c_str());
      }
    } else icon_only++;
  }
  for(auto* c=e->first;c;c=c->next) audit(s,c,path,checked,icon_only);
}
TEST(text_centered_controls_across_gallery) {
  Router router(gallery::routes::kTable);
  Screen s({.viewport={1280,820},.scale=1.5f});
  s.on_error = fail_screen;
  s.mount(gallery::Gallery,gallery::GalleryProps{.router = &router, .stats = false});
  u32 checked=0,icon_only=0,routes=0;
  for(const Route* route:gallery::routes::kTable) {
    String url("/");
    url.append(route==&gallery::routes::Missing ? Str("missing-centering-test") : route->path);
    router.navigate(url.str());
    s.act();
    REQUIRE(router.matches().len && router.matches()[router.matches().len-1]->route==route);
    audit(s,s.doc.root,route->path,checked,icon_only);
    routes++;
  }
  EXPECT(checked>0);
  if(test::verbose()) printf("  %u routes, %u control labels checked, %u controls without in-flow text\n",routes,checked,icon_only);
}

// text-box-trim (ui/style.h). Expected sizes come from the primary face (its cap height, rounded in
// device px like the line box metrics), so the checks hold for any system font.
static constexpr Str kTrimmedCell = "min-w-0 overflow-x-clip text-ellipsis whitespace-nowrap text-box-trim-both text-box-edge-cap";

static f32 cap_device_px(const text::TextLayout* t) {
  const text::Font* f = t->faces.len ? t->faces[0].font : nullptr;
  if (!f || f->cap_height <= 0 || !f->upem) return roundf(t->ascent * t->params.scale);
  return roundf((f32)f->cap_height * t->params.size * t->params.scale / (f32)f->upem);
}

static StateHandle<u32> g_trim_mode;
static Node* TrimRow() {
  static constexpr Str kModes[] = {"whitespace-nowrap", "whitespace-nowrap text-box-trim-both text-box-edge-cap",
                                   "whitespace-nowrap text-box-trim-both"};
  StateHandle<u32> mode = g_trim_mode = use_state(1u);
  return div("flex h-[26px] w-[300px] items-center text-[14px] leading-5",
             txt(kModes[mode.get()], "Readme.md")->test_id("label"))->test_id("row");
}

TEST(text_box_trim_centers_the_caps_in_a_row) {
  Screen s({.viewport={400,200},.scale=1.5f});
  s.on_error = fail_screen;
  s.mount(TrimRow);
  Element* row = s.get_by_test_id("row");
  Element* label = s.get_by_test_id("label");
  REQUIRE(row && label);
  text::TextLayout* t = s.rt.text_of(label);
  f32 cap = cap_device_px(t);
  // The box is the caps: the cap height above the baseline, the baseline at its bottom.
  Rect r = s.box(row), b = s.box(label);
  EXPECTF(fabsf(b.h() * 1.5f - cap) < 1e-3f, "the label %.2f device px tall, its caps %.0f", (f64)(b.h() * 1.5f), (f64)cap);
  EXPECT_NEAR(text::text_first_baseline(t) * 1.5f, cap, 1e-3f);
  EXPECT_EQ(text::text_height(t, -1), text::text_size(t).y);
  // In a 26 px row (39 device px): as much room above the caps as below the baseline.
  f32 above = (b.y0 - r.y0) * 1.5f, below = (r.y1 - b.y1) * 1.5f;
  EXPECTF(fabsf(above - below) <= 0.5f, "%.2f device px above the caps, %.2f below the baseline", (f64)above, (f64)below);
  if (test::verbose())
    printf("  label %.0f device px (caps %.0f): %.1f above, %.1f below\n", (f64)(b.h() * 1.5f), (f64)cap, (f64)above, (f64)below);
  EXPECT(check_center(s, row, 0.5f / 1.5f));
  // The classes re-lay the same element out: off is the 30 device px line box; the text edge keeps
  // the ascent and descent; and back.
  struct Step { u32 mode; f32 h; };
  const Step steps[] = {{0, 30}, {1, cap}, {2, roundf(t->ascent * 1.5f) + roundf(t->descent * 1.5f)}, {1, cap}, {0, 30}};
  for (const Step& step : steps) {
    g_trim_mode.set(step.mode);
    s.act();
    REQUIRE(s.get_by_test_id("label") == label);
    EXPECTF(fabsf(s.box(label).h() * 1.5f - step.h) < 1e-3f, "mode %u: %.2f device px tall, expected %.0f", step.mode,
            (f64)(s.box(label).h() * 1.5f), (f64)step.h);
  }
  g_trim_mode = {};
}

TEST(text_box_trim_keeps_the_ellipsis_and_paints_descenders) {
  Screen s({.viewport={200,120},.scale=1.5f,.pixels=true});
  s.on_error = fail_screen;
  s.mount(+[]() {
    return div("flex w-[90px] flex-col gap-4 bg-white pb-8 text-[14px] leading-5 text-black",
               txt(kTrimmedCell, "quarterly-report-final-v2.xlsx")->test_id("cell"),
               txt(kTrimmedCell, "going")->test_id("going"));
  });
  Element* cell = s.get_by_test_id("cell");
  Element* going = s.get_by_test_id("going");
  REQUIRE(cell && going);
  // The name still ends with the ellipsis in its 90 px cell, on a box the caps tall.
  text::TextLayout* t = s.rt.text_of(cell);
  REQUIRE_EQ(t->lines.len, 1u);
  EXPECT(t->lines[0].ellipsis_at != 0xFFFFFFFF);
  EXPECT_NEAR(s.box(cell).w(), 90, 1e-3f);
  EXPECT_NEAR(s.box(cell).h() * 1.5f, cap_device_px(t), 1e-3f);
  // The trimmed box ends at the baseline: the g paints below it, inside the text's ink.
  Rect b = s.box(going), ink = s.rt.text_ink(going);
  text::TextLayout* g = s.rt.text_of(going);
  EXPECTF(ink.y1 >= b.h() + g->descent, "ink to %.2f, box %.2f tall, descent %.2f", (f64)ink.y1, (f64)b.h(), (f64)g->descent);
  u32 inked = 0;
  i32 baseline = (i32)roundf(b.y1 * 1.5f), descent = (i32)roundf(g->descent * 1.5f);
  for (i32 y = baseline + 1; y < baseline + descent; y++)
    for (i32 x = (i32)(b.x0 * 1.5f); x < (i32)(b.x1 * 1.5f); x++) inked += s.pixel(x, y).r < 160;
  EXPECTF(inked > 0, "no ink in the %d device px below the box", descent - 1);
}

TEST(text_box_trim_ends_at_the_last_shown_line) {
  Screen s({.viewport={400,200},.scale=1.5f});
  s.on_error = fail_screen;
  s.mount(+[]() {
    return div("w-[300px] text-[14px] leading-8",
               txt("line-clamp-2 whitespace-pre-line text-box-trim-both", "one\ntwo\nthree")->test_id("clamped"));
  });
  Element* e = s.get_by_test_id("clamped");
  REQUIRE(e);
  text::TextLayout* t = s.rt.text_of(e);
  REQUIRE_EQ(t->lines.len, 2u);
  EXPECT_EQ(t->total_lines, 3u);
  // Text edge, both ends: line 1's half-leading goes above, line 2's below (not line 3's): one
  // line height and line 2's ascent and descent, in device px.
  f32 lh = t->line_height * 1.5f, a = roundf(t->ascent * 1.5f), d = roundf(t->descent * 1.5f);
  EXPECTF(fabsf(s.box(e).h() * 1.5f - (lh + a + d)) < 1e-3f, "%.2f device px tall, expected %.0f", (f64)(s.box(e).h() * 1.5f),
          (f64)(lh + a + d));
  EXPECT_NEAR(text::text_last_baseline(t) * 1.5f, lh + a, 1e-3f);
  EXPECT_EQ(text::text_height(t, -1), text::text_size(t).y);
}

// A block-level text's last baseline places an inline-block on its line: whole line heights below
// the first, also where a negative half-leading makes the text edge trims grow the box, and at line
// heights so tight that the box ends above the last baseline or more than a line height below it.
TEST(text_box_trim_last_baseline_aligns_an_inline_block) {
  Screen s({.viewport={400,200},.scale=1.5f});
  s.on_error = fail_screen;
  s.mount(+[]() {
    auto row = [&](Str leading, Str trim, Str text, Str two, Str one) {
      return div(leading, div("inline-block", txt(trim, text)->test_id(two)),
                 div("inline-block", txt("block whitespace-nowrap", "three")->test_id(one)));
    };
    return div(
        "w-[300px] text-[14px]",
        row("leading-5", "block whitespace-pre-line text-box-trim-both text-box-edge-cap", "one\ntwo", "cap-two", "cap-one"),
        row("leading-[8px]", "block whitespace-pre-line text-box-trim-both", "one\ntwo", "tight-two", "tight-one"),
        row("leading-[7px]", "block whitespace-pre-line text-box-trim-start", "one\ntwo\nfour", "start-three", "start-one"),
        row("leading-[3px]", "block whitespace-pre-line text-box-trim-both", "one\ntwo\nfour", "both-three", "both-one"),
        row("leading-[2px]", "block whitespace-pre-line text-box-trim-end", "one\ntwo\nfour", "end-three", "end-one"));
  });
  struct Row { Str two, one; u32 lines; };
  static constexpr Row kRows[] = {{"cap-two", "cap-one", 2},
                                  {"tight-two", "tight-one", 2},
                                  {"start-three", "start-one", 3},
                                  {"both-three", "both-one", 3},
                                  {"end-three", "end-one", 3}};
  for (const Row& p : kRows) {
    Element* a = s.get_by_test_id(p.two);
    Element* b = s.get_by_test_id(p.one);
    REQUIRE(a && b);
    REQUIRE_EQ(s.rt.text_of(a)->lines.len, p.lines);
    f32 last = s.box(a).y0 + text::text_last_baseline(s.rt.text_of(a));
    f32 line = s.box(b).y0 + text::text_first_baseline(s.rt.text_of(b));
    EXPECTF(fabsf(last - line) < 1e-3f, "%.*s: the last line's baseline at %.2f, the line's at %.2f", (int)p.two.len(), p.two.ptr,
            (f64)last, (f64)line);
  }
}

TEST(text_box_trim_uses_the_primary_face_for_every_script) {
  Screen s({.viewport={400,200},.scale=1.5f});
  s.on_error = fail_screen;
  s.mount(+[]() {
    return div("flex w-[300px] flex-col text-[14px] leading-5",
               txt(kTrimmedCell, "\u5831\u544a\u66f8.txt")->test_id("cjk"),
               txt(kTrimmedCell, "report.txt")->test_id("latin"));
  });
  Element* cjk = s.get_by_test_id("cjk");
  Element* latin = s.get_by_test_id("latin");
  REQUIRE(cjk && latin);
  f32 cap = cap_device_px(s.rt.text_of(latin));
  EXPECT_NEAR(s.box(latin).h() * 1.5f, cap, 1e-3f);
  EXPECT_NEAR(s.box(cjk).h() * 1.5f, cap, 1e-3f);
  EXPECT_EQ(text::text_first_baseline(s.rt.text_of(cjk)), text::text_first_baseline(s.rt.text_of(latin)));
}

TEST(text_box_trim_skips_inputs_and_nested_text) {
  Screen s({.viewport={400,300},.scale=1.5f});
  s.on_error = fail_screen;
  s.mount(+[]() {
    return div("flex w-[300px] flex-col text-[14px] leading-5",
               el(Tag::Input, "h-[26px] text-box-trim-both text-box-edge-cap")->default_value("going")->test_id("trimmed"),
               el(Tag::Input, "h-[26px]")->default_value("going")->test_id("plain"),
               div("text-box-trim-both text-box-edge-cap", "Readme.md")->test_id("text-node"),
               div("text-box-trim-both text-box-edge-cap", txt("whitespace-nowrap", "Readme.md"))->test_id("nested"));
  });
  Element* trimmed = s.get_by_test_id("trimmed");
  Element* plain = s.get_by_test_id("plain");
  REQUIRE(trimmed && plain);
  // An input places its text by its padding and height: the classes change nothing.
  Rect a = text_field_caret_rect(&s.rt.text_input, trimmed), b = text_field_caret_rect(&s.rt.text_input, plain);
  EXPECT(!a.empty());
  EXPECT_NEAR(a.y0 - s.box(trimmed).y0, b.y0 - s.box(plain).y0, 1e-3f);
  EXPECT_NEAR(a.h(), b.h(), 1e-3f);
  TextField* f = text_field(&s.rt.text_input, trimmed);
  REQUIRE(f && f->block.paras.len);
  EXPECT(f->block.paras[0].layout->params.box_trim == TextBoxTrim::None);
  // A div's own lines are not trimmed, and its text children do not inherit the trim.
  EXPECT_NEAR(s.box(s.get_by_test_id("text-node")).h(), 20, 1e-3f);
  EXPECT_NEAR(s.box(s.get_by_test_id("nested")).h(), 20, 1e-3f);
}

// A text never clips its own glyphs: paint draws them with its parent's clip. A cap-trimmed
// `truncate` label paints its descenders below its box, and only an ancestor's clip cuts them.
// The clipping parent is a flex box, so it is as tall as the trimmed label (a block parent would
// hold the label in a 20 px line box and end below the descenders).
struct TrimInkProps { Str classes; bool clipped; };
static Node* TrimInk(const TrimInkProps& p) {
  Node* label = txt(p.classes, "gypjq")->test_id("label");
  return div("flex w-[100px] flex-col bg-white px-[4px] pt-[2px] pb-[20px] text-[14px] leading-5 text-black",
             p.clipped ? div("flex overflow-hidden", label)->test_id("clip") : label)->test_id("page");
}

#if IW_DEBUG
static u32 g_trim_logs;
#endif

TEST(text_box_trim_only_an_ancestor_clips_descenders) {
#if IW_DEBUG
  struct LogScope {
    decltype(iw_test_log_observer) previous = iw_test_log_observer;
    ~LogScope() { iw_test_log_observer = previous; }
  } scope;
  iw_test_log_observer = [](const char* msg) { g_trim_logs += strstr(msg, "text-box-trim") != nullptr; };
#endif
  struct Row { Str name; TrimInkProps props; };
  static constexpr Row kRows[] = {{"a, truncate", {"truncate text-box-trim-both text-box-edge-cap", false}},
                                  {"b, a start trim", {"truncate text-box-trim-start text-box-edge-cap", false}},
                                  {"c, a in an overflow-hidden parent", {"truncate text-box-trim-both text-box-edge-cap", true}}};
  u32 below[3] = {}, logs[3] = {};
  for (u32 i = 0; i < 3; i++) {
#if IW_DEBUG
    g_trim_logs = 0;
#endif
    Screen s({.viewport={200,80},.scale=1.5f,.pixels=true});
    s.on_error = fail_screen;
    s.mount(TrimInk, kRows[i].props);
    Element* label = s.get_by_test_id("label");
    Element* page = s.get_by_test_id("page");
    Element* clip = s.query_by_test_id("clip");
    REQUIRE(label && page && !clip == !kRows[i].props.clipped);
    // Ink in the white page below the label's box, which ends at the baseline.
    Rect b = s.box(label), p = s.box(page);
    if (clip) EXPECT_NEAR(s.box(clip).y1, b.y1, 1e-3f);
    for (i32 y = (i32)roundf(b.y1 * 1.5f); y < (i32)roundf(p.y1 * 1.5f); y++)
      for (i32 x = (i32)roundf(p.x0 * 1.5f); x < (i32)roundf(p.x1 * 1.5f); x++) below[i] += s.pixel(x, y).r < 160;
#if IW_DEBUG
    logs[i] = g_trim_logs;
#endif
    if (test::verbose())
      printf("  %.*s: %u ink px below the box, %u log lines\n", (int)kRows[i].name.len(), kRows[i].name.ptr, below[i], logs[i]);
  }
  // a: the label's own truncate does not cut its descenders, and nothing is logged.
  EXPECTF(below[0] > 0, "a: no ink below the box");
  EXPECT_EQ(logs[0], 0u);
  // b: nothing logged either.
  EXPECT_EQ(logs[1], 0u);
  // c: the parent ends at the baseline and clips there.
  EXPECT_EQ(below[2], 0u);
}
}  // namespace iw::ui::test_text_centering
