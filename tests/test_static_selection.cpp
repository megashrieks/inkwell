#include "test.h"
#include "ui/static_selection_internal.h"
#include "ui/testing.h"
#include "ui/components/code_block.h"
#include "ui/text_input.h"
#include "text/positioned_glyph_cache.h"
#include "ui/events.h"
#include "ui/virtual_list.h"

namespace iw::ui::test_static_selection {

TEST(static_selection_editability_linear_visits) {
  // Isolate copy from shaping/layout: 10k editable spans sharing a 100-wrapper path.
  constexpr u32 depth = 100, spans = 10000;
  Document doc;
  Style root_style, inline_style;
  root_style.user_select = UserSelect::Text;
  inline_style.layout.display = Display::Inline;
  Element root, start, end;
  doc.root = &root;
  root.style = &root_style;
  Array<Element> wrappers, nodes;
  wrappers.resize(depth);
  nodes.resize(2 * spans);
  Element* parent = &root;
  for (auto& wrap : wrappers) {
    wrap.style = &inline_style;
    append_child(parent, &wrap);
    parent = &wrap;
  }
  start.tag = end.tag = Tag::Text;
  start.style = end.style = &inline_style;
  start.text = "A";
  end.text = "B";
  append_child(parent, &start);
  const Attr editable{"contenteditable", "true"};
  for (u32 i = 0; i < spans; ++i) {
    Element &span = nodes[2*i], &draft = nodes[2*i + 1];
    span.tag = Tag::Span;
    span.set_attrs({&editable, 1});
    draft.tag = Tag::Text;
    draft.text = "draft";
    span.style = draft.style = &inline_style;
    append_child(parent, &span);
    append_child(&span, &draft);
  }
  append_child(parent, &end);
  EXPECT(static_selection::set(&doc, {&end, 1}, {&start, 0}));
  iw_test_editability_visits = 0;
  EXPECT_EQ(static_selection::extract(&doc).str(), "AB");
  if (test::verbose()) printf("  editable-setting visits: %u\n", iw_test_editability_visits);
  EXPECT(iw_test_editability_visits > 0 && iw_test_editability_visits <= 4 * (spans + depth + 3));
  window_shutdown(&doc);
}

TEST(static_selection_review_excluded_block_flow) {
  testing::Screen s;
  s.mount(+[]() {
    return div("relative select-text", txt("", "left")->test_id("left"),
                  div("absolute select-none", "decoration"), div("fixed select-none", "pinned"),
                  txt("", "right")->test_id("right"), div("select-none", "gutter"),
                  txt("", "tail")->test_id("tail"));
  });
  auto* left = s.get_by_test_id("left");
  auto* right = s.get_by_test_id("right");
  auto* tail = s.get_by_test_id("tail");
  REQUIRE(static_selection::set(&s.doc, {left, 0}, {right, 5}));
  EXPECT(static_selection::extract(&s.doc).str() == "leftright");
  REQUIRE(static_selection::set(&s.doc, {tail, 4}, {right, 0}));
  EXPECT(static_selection::extract(&s.doc).str() == "right\ntail");
}

TEST(static_selection_review_editable_host) {
  testing::Screen s;
  s.mount(+[]() {
    return div("select-text", txt("", "A")->test_id("a"),
                  el(Tag::Span, "", txt("", "draft")->test_id("draft"))->attr("contenteditable", "true"),
                  txt("", "B")->test_id("b"),
                  el(Tag::Span, "", "private",
                        el(Tag::Span, "", txt("", "C")->test_id("c"))->attr("contenteditable", "false"),
                        "private")->attr("contenteditable", ""), txt("", "D")->test_id("d"));
  });
  auto* a = s.get_by_test_id("a");
  auto* b = s.get_by_test_id("b");
  auto* draft = s.get_by_test_id("draft");
  auto* c = s.get_by_test_id("c");
  auto* d = s.get_by_test_id("d");
  REQUIRE(a && b && draft && c && d);
  REQUIRE(static_selection::set(&s.doc, {a, 0}, {b, 1}));
  EXPECT(static_selection::extract(&s.doc).str() == "AB");
  EXPECT(!static_selection::set(&s.doc, {draft, 1}, {b, 1}));
  EXPECT(!static_selection::set(&s.doc, {a, 0}, {draft, 2}));
  REQUIRE(static_selection::set(&s.doc, {b, 0}, {d, 1}));
  EXPECT(static_selection::extract(&s.doc).str() == "BCD");
  REQUIRE(static_selection::set(&s.doc, {c, 0}, {d, 1}));
  EXPECT(static_selection::extract(&s.doc).str() == "CD");
}

TEST(static_selection_exact_cross_element_text) {
  testing::Screen s;
  s.mount(+[]() {
    return div("select-text", txt("", "Hello")->test_id("a"),
                  div("select-none", txt("select-all", "1")->test_id("gutter")),
                  txt("", "World")->test_id("b"), el(Tag::Span, "select-auto", "  !"),
                  div("whitespace-pre", txt("", "\t\xc3\xa9\n tail")->test_id("c")));
  });
  auto* a = s.get_by_test_id("a");
  auto* b = s.get_by_test_id("b");
  auto* c = s.get_by_test_id("c");
  REQUIRE(a && b && c);
  REQUIRE(static_selection::set(&s.doc, {a, 2}, {b, 2}));
  EXPECT(static_selection::extract(&s.doc).str() == "llo\nWo");
  REQUIRE(static_selection::set(&s.doc, {c, 4}, {a, 2}));
  EXPECT(static_selection::extract(&s.doc).str() == "llo\nWorld  !\n\t\xc3\xa9\n");
  REQUIRE(static_selection::set(&s.doc, {c, 3}, {c, 1}));
  EXPECT(static_selection::extract(&s.doc).str() == "\xc3\xa9");
  EXPECT(!static_selection::set(&s.doc, {c, 2}, {c, 3}));
  EXPECT(static_selection::extract(&s.doc).str().empty());
  EXPECT(!static_selection::set(&s.doc, {s.get_by_test_id("gutter"), 0}, {b, 1}));
}

TEST(static_selection_opt_in_and_root_constraints) {
  testing::Screen s;
  s.mount(+[]() {
    return div("", txt("select-auto", "default")->test_id("default"),
                  div("select-all", txt("", "one")->test_id("one")),
                  div("select-text", txt("", "two")->test_id("two")));
  });
  auto* plain = s.get_by_test_id("default");
  auto* a = s.get_by_test_id("one");
  auto* b = s.get_by_test_id("two");
  REQUIRE(plain && a && b);
  EXPECT(!static_selection::set(&s.doc, {plain, 1}, {plain, 3}));
  EXPECT(!static_selection::set(&s.doc, {a, 0}, {b, 0}));
  REQUIRE(static_selection::set(&s.doc, {a, 0}, {a, 3}));
  EXPECT(static_selection::extract(&s.doc).str() == "one");
}

TEST(static_selection_retained_and_unmounted_endpoints) {
  for (int reverse = 0; reverse < 2; ++reverse) {
    testing::Screen s;
    s.mount(+[]() {
      auto step = use_state(0);
      return div("select-text", txt("", step.get() ? Str("x") : Str("long"))->test_id("a"),
                    step.get() != 2 ? txt("", "end")->test_id("b") : nullptr,
                    el(Tag::Button, "", "advance")->test_id("step")
                        ->on_click([step] { step.set(step.get() + 1); }));
    });
    auto* a = s.get_by_test_id("a");
    auto* b = s.get_by_test_id("b");
    REQUIRE(a && b);
    static_selection::Point x{a, 2}, y{b, 1};
    REQUIRE(static_selection::set(&s.doc, reverse ? y : x, reverse ? x : y));
    EXPECT(static_selection::extract(&s.doc).str() == "nge");
    s.click(s.get_by_test_id("step"));
    EXPECT(static_selection::extract(&s.doc).str() == "e");
    s.click(s.get_by_test_id("step"));
    EXPECT(static_selection::extract(&s.doc).str().empty());
    s.click(s.get_by_test_id("step"));
    REQUIRE(s.get_by_test_id("b"));
    EXPECT(static_selection::extract(&s.doc).str().empty());
  }
}

TEST(static_selection_uses_current_order_after_keyed_move) {
  testing::Screen s;
  s.mount(+[]() {
    auto flipped = use_state(false);
    return div("", div("select-text", repeat(2, [&](u32 i) {
      bool b = (i != 0) != flipped.get();
      return div("", txt("", b ? Str("beta") : Str("alpha"))
                            ->test_id(b ? Str("b") : Str("a")))->key(b ? 2 : 1);
    })), el(Tag::Button, "", "flip")->test_id("flip")->on_click([flipped] { flipped.set(true); }));
  });
  auto* a = s.get_by_test_id("a");
  auto* b = s.get_by_test_id("b");
  REQUIRE(static_selection::set(&s.doc, {a, 2}, {b, 1}));
  EXPECT(static_selection::extract(&s.doc).str() == "pha\nb");
  s.click(s.get_by_test_id("flip"));
  REQUIRE(s.get_by_test_id("a") == a && s.get_by_test_id("b") == b);
  EXPECT(static_selection::extract(&s.doc).str() == "eta\nal");
}

// ---- Pointer, keys, highlight (the runtime glue).
using platform::EventKind;
using platform::Key;
using platform::MouseButton;
using testing::Screen;

#if IW_OS_MACOS
constexpr u8 kCmd = platform::ModSuper;
#else
constexpr u8 kCmd = platform::ModCtrl;
#endif

static void route(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

// The window point of the caret before byte i of a text leaf, or of el's first one (the middle of
// its line, inside the leaf's box).
static V2 caret(Screen& s, Element* el, u32 i) {
  s.act();
  Element* leaf = el;
  while (leaf && leaf->tag != Tag::Text) leaf = leaf->first;
  EXPECT(leaf);
  if (!leaf) return {};
  Rect c = text::text_caret_rect(s.rt.text_of(leaf), {i});
  Rect b = s.box(leaf);
  return {clamp(b.x0 + c.x0, b.x0 + 0.5f, b.x1 - 0.5f), b.y0 + (c.y0 + c.y1) * 0.5f};
}

static void mouse(Screen& s, EventKind k, V2 p, u8 clicks = 1, u8 mods = 0) {
  platform::Event e = {.kind = k, .mods = mods, .button = MouseButton::Left, .pos = p};
  if (k == EventKind::MouseDown) e.clicks = clicks;
  e.time = s.clock;
  s.rt.input(e);
  s.act();
}

// Presses 1..n at p, as a quick series of clicks.
static void clicks(Screen& s, V2 p, u8 n, u8 mods = 0) {
  mouse(s, EventKind::MouseMove, p, 1, mods);
  for (u8 i = 1; i <= n; i++) {
    mouse(s, EventKind::MouseDown, p, i, mods);
    mouse(s, EventKind::MouseUp, p, i, mods);
  }
}

static void drag(Screen& s, V2 from, V2 to) {
  mouse(s, EventKind::MouseMove, from);
  mouse(s, EventKind::MouseDown, from);
  mouse(s, EventKind::MouseMove, {(from.x + to.x) * 0.5f, (from.y + to.y) * 0.5f});
  mouse(s, EventKind::MouseMove, to);
  mouse(s, EventKind::MouseUp, to);
}

static bool selected(Screen& s, Str text) {
  String got = s.selected_text();
  if (got.str() == text) return true;
  if (test::verbose()) printf("  selected: \"%.*s\"\n", (int)got.len(), got.c_str());
  return false;
}

static Node* TwoLines() {
  return div("p-4", div("select-text", div("", txt("", "alpha beta gamma")->test_id("a")),
                              div("", txt("", "second line")->test_id("b")))->test_id("region"),
                div("", "plain text")->test_id("plain"));
}

TEST(static_selection_pointer_drag_both_ways_and_click_clears) {
  Screen s;
  route(s);
  s.mount(TwoLines);
  Element* a = s.get_by_test_id("a");
  Element* b = s.get_by_test_id("b");
  REQUIRE(a && b);
  drag(s, caret(s, a, 2), caret(s, b, 3));
  EXPECT(selected(s, "pha beta gamma\nsec"));
  drag(s, caret(s, b, 3), caret(s, a, 2));  // a new press starts over
  EXPECT(selected(s, "pha beta gamma\nsec"));
  clicks(s, caret(s, a, 4), 1);  // a click collapses the selection
  EXPECT(s.selected_text().str().empty());
  drag(s, caret(s, a, 6), caret(s, a, 10));
  EXPECT(selected(s, "beta"));
  s.click(s.get_by_text("plain text"));  // outside any region
  EXPECT(s.selected_text().str().empty());
}

TEST(static_selection_word_line_and_shift_extend) {
  Screen s;
  route(s);
  s.mount(TwoLines);
  Element* a = s.get_by_test_id("a");
  Element* b = s.get_by_test_id("b");
  REQUIRE(a && b);
  clicks(s, caret(s, a, 8), 2);
#if IW_OS_WINDOWS
  EXPECT(selected(s, "beta "));  // Windows words take their trailing spaces
#else
  EXPECT(selected(s, "beta"));
#endif
  clicks(s, caret(s, a, 8), 3);
  EXPECT(selected(s, "alpha beta gamma"));
  s.triple_click(b);
  EXPECT(selected(s, "second line"));
  // A double-click drag extends by words.
  V2 from = caret(s, a, 8), to = caret(s, b, 8);
  clicks(s, from, 1);
  mouse(s, EventKind::MouseDown, from, 2);
  mouse(s, EventKind::MouseMove, to);
  mouse(s, EventKind::MouseUp, to);
  EXPECT(selected(s, "beta gamma\nsecond line"));
  // Shift-click extends from the anchor of the last press.
  clicks(s, caret(s, a, 2), 1);
  clicks(s, caret(s, b, 6), 1, platform::ModShift);
  EXPECT(selected(s, "pha beta gamma\nsecond"));
  clicks(s, caret(s, a, 6), 1, platform::ModShift);
  EXPECT(selected(s, "pha "));
}

TEST(static_selection_presses_that_keep_or_skip) {
  Screen s;
  route(s);
  s.mount(+[]() {
    return div("select-text", txt("", "selectable words")->test_id("a"),
                  div("", txt("", "guarded text")->test_id("guard"))
                      ->on(EventType::PointerDown, [](Event& e) { e.prevent_default(); }),
                  el(Tag::Button, "", "Action")->test_id("button"),
                  div("select-none", txt("", "decoration")->test_id("none")));
  });
  Element* a = s.get_by_test_id("a");
  REQUIRE(a);
  REQUIRE(s.select_text(a, 0, 10));
  EXPECT(selected(s, "selectable"));
  s.click(s.get_by_test_id("guard"));  // a prevented press
  EXPECT(selected(s, "selectable"));
  s.click(s.get_by_test_id("button"));
  EXPECT(selected(s, "selectable"));
  s.click(s.get_by_test_id("none"));  // select-none text neither clears nor starts a drag
  EXPECT(selected(s, "selectable"));
  drag(s, caret(s, s.get_by_test_id("none"), 2), caret(s, a, 3));
  EXPECT(selected(s, "selectable"));
}

static constexpr CodeFile kCode[] = {{"lines.txt", syntax::Lang::Plain, "alpha\nbeta\ngamma", {}}};

TEST(static_selection_code_block_copy_skips_the_gutter) {
  Screen s;
  route(s);
  s.mount(CodeBlock, {.files = {kCode, 1}, .title = "Lines", .numbers = true});
  Element* alpha = s.get_by_text("alpha");
  Element* beta = s.get_by_text("beta");
  Element* panel = alpha;
  while (panel && panel->style->user_select != UserSelect::Text) panel = panel->parent;
  REQUIRE(alpha && beta && panel);
  drag(s, caret(s, alpha, 2), caret(s, beta, 2));
  EXPECT(selected(s, "pha\nbe"));
  s.key(Key::C, kCmd);
  EXPECT(s.clipboard.str() == "pha\nbe");
  s.triple_click(beta);
  EXPECT(selected(s, "beta"));
  // A drag from the line numbers starts nothing.
  drag(s, caret(s, s.get_by_text("3"), 0), caret(s, alpha, 1));
  EXPECT(selected(s, "beta"));
  s.focus(panel);
  s.key(Key::A, kCmd);
  EXPECT(selected(s, "alpha\nbeta\ngamma"));
  s.key(Key::C, kCmd);
  EXPECT(s.clipboard.str() == "alpha\nbeta\ngamma");
}

TEST(static_selection_select_all_stays_in_the_focused_region) {
  Screen s;
  route(s);
  s.mount(+[]() {
    return div("", div("select-text", txt("", "outside")),
                  div("select-text", txt("", "intro"),
                         div("select-all", txt("", "nested"))->tab_index(0)->test_id("nested"))
                      ->tab_index(0)->test_id("region"),
                  el(Tag::Input, "")->test_id("input"), div("", "plain")->tab_index(0)->test_id("plain"));
  });
  s.focus(s.get_by_test_id("nested"));
  s.key(Key::A, kCmd);
  EXPECT(selected(s, "nested"));
  s.focus(s.get_by_test_id("region"));
  s.key(Key::A, kCmd);
  EXPECT(selected(s, "intro\nnested"));
  s.focus(s.get_by_test_id("input"));  // a text control selects its own value
  s.key(Key::A, kCmd);
  EXPECT(selected(s, "intro\nnested"));
  s.focus(s.get_by_test_id("plain"));  // focus outside any region: nothing
  s.key(Key::A, kCmd);
  EXPECT(selected(s, "intro\nnested"));
  s.blur();  // no focus: the region selected in
  REQUIRE(s.select_text(s.get_by_text("nested"), 1, 2));
  s.key(Key::A, kCmd);
  EXPECT(selected(s, "intro\nnested"));
  s.clipboard.clear();
  s.clipboard.append("kept");
  s.click(s.get_by_text("plain"));
  s.key(Key::C, kCmd);  // nothing selected: the clipboard keeps its text
  EXPECT(s.clipboard.str() == "kept");
}

TEST(static_selection_rtl_drag_and_highlight) {
  Screen s;
  route(s);
  s.mount(+[]() {
    return div("p-4 w-[300px]", div("select-text", txt("", "\u05D0\u05D1\u05D2 \u05D3\u05D4\u05D5")->test_id("t"))
                                       ->attr("dir", "rtl"));
  });
  Element* t = s.get_by_test_id("t");
  REQUIRE(t);
  // The logical start is on the right: dragging leftwards selects the first word.
  V2 from = caret(s, t, 0), to = caret(s, t, 7);
  EXPECT(from.x > to.x);
  drag(s, from, to);
  EXPECT(selected(s, "\u05D0\u05D1\u05D2 "));
  u32 lo, hi;
  REQUIRE(static_selection::range(&s.doc, t, &lo, &hi));
  EXPECT(lo == 0 && hi == 7);
  Array<Rect> rects;
  text::text_selection_rects(s.rt.text_of(t), lo, hi, &rects);
  REQUIRE(rects.len == 1);
  Rect b = s.box(t);
  EXPECT(b.x0 + rects[0].x0 >= to.x - 1 && b.x0 + rects[0].x1 <= from.x + 1);
  clicks(s, caret(s, t, 9), 2);
  EXPECT(selected(s, "\u05D3\u05D4\u05D5"));
}

static StateHandle<bool> g_shown;

TEST(static_selection_unmount_clears_the_range_and_the_drag) {
  Screen s;
  route(s);
  s.mount(+[]() {
    g_shown = use_state(true);
    return div("p-4", g_shown.get() ? div("select-text", txt("", "first line")->test_id("a"),
                                                div("", txt("", "second line")->test_id("b")))
                                       : nullptr,
                  div("", "after"));
  });
  Element* a = s.get_by_test_id("a");
  Element* b = s.get_by_test_id("b");
  REQUIRE(a && b);
  V2 from = caret(s, a, 1), to = caret(s, b, 3);
  mouse(s, EventKind::MouseMove, from);
  mouse(s, EventKind::MouseDown, from);
  mouse(s, EventKind::MouseMove, to);
  EXPECT(selected(s, "irst line\nsec"));
  REQUIRE(static_selection::peek(&s.doc)->drag);
  g_shown.set(false);  // unmounted mid-drag
  s.act();
  REQUIRE(!s.query_by_text("first line"));
  const static_selection::State* st = static_selection::peek(&s.doc);
  REQUIRE(st);
  EXPECT(!st->drag && !st->capture && !st->root && !st->anchor.text && !st->focus.text);
  EXPECT(!st->from.text && !st->to.text);
  EXPECT(s.selected_text().str().empty());
  mouse(s, EventKind::MouseMove, {from.x, to.y + 40});  // the gesture goes on over nothing
  s.advance(100);
  mouse(s, EventKind::MouseUp, {from.x, to.y + 40});
  s.key(Key::C, kCmd);
  EXPECT(s.selected_text().str().empty());
  g_shown = {};
}

static Node* Scroller() {
  return div("p-4", div("h-[100px] w-[200px] overflow-auto select-text", repeat(40, [&](u32 i) {
                         return div("h-5", txt("", fmt("row %u", i)));
                       }))->test_id("scroller"));
}

TEST(static_selection_drag_auto_scrolls_past_the_edge) {
  Screen s({.viewport = {400, 300}});
  route(s);
  s.mount(Scroller);
  Element* sc = s.get_by_test_id("scroller");
  Element* first = s.get_by_text("row 0");
  REQUIRE(sc && first);
  Rect box = s.box(sc);
  V2 from = caret(s, first, 1), below = {from.x + 10, box.y1 + 30};
  mouse(s, EventKind::MouseMove, from);
  mouse(s, EventKind::MouseDown, from);
  mouse(s, EventKind::MouseMove, below);
  f32 y0 = sc->scroll().y;
  usize len0 = s.selected_text().len();
  s.advance(200);
  f32 y1 = sc->scroll().y;
  usize len1 = s.selected_text().len();
  EXPECT(y1 > y0);
  EXPECT(len1 > len0);  // the selection follows the rows scrolled in
  s.advance(200);
  EXPECT(sc->scroll().y > y1);
  EXPECT(s.selected_text().len() > len1);
  String text = s.selected_text();
  EXPECT(starts_with(text.str(), "ow 0\nrow 1\n"));
  mouse(s, EventKind::MouseUp, below);
  f32 y2 = sc->scroll().y;
  s.advance(300);
  EXPECT_EQ(sc->scroll().y, y2);  // released: no more steps
  // Above the top edge it scrolls back.
  V2 mid = {from.x, (box.y0 + box.y1) * 0.5f};
  mouse(s, EventKind::MouseMove, mid);
  mouse(s, EventKind::MouseDown, mid);
  mouse(s, EventKind::MouseMove, {mid.x, box.y0 - 10});
  s.advance(200);
  EXPECT(sc->scroll().y < y2);
  mouse(s, EventKind::MouseUp, {mid.x, box.y0 - 10});
}

static Node* ManyLines() {
  return div("select-text", repeat(25, [&](u32 i) {
    return div("h-5", txt("", fmt("line %02u of the selectable text", i)));
  }));
}

TEST(static_selection_damages_only_changed_lines) {
  Screen s({.viewport = {400, 600}});
  route(s);
  s.mount(ManyLines);
  Element* l2 = s.get_by_text("line 02 of the selectable text");
  Element* l10 = s.get_by_text("line 10 of the selectable text");
  Element* l11 = s.get_by_text("line 11 of the selectable text");
  REQUIRE(l2 && l10 && l11);
  V2 from = caret(s, l2, 3);
  mouse(s, EventKind::MouseMove, from);
  mouse(s, EventKind::MouseDown, from);
  mouse(s, EventKind::MouseMove, caret(s, l10, 5));
  u64 line_px = 400 * 20;
  // The focus moves within one line: that line repaints.
  mouse(s, EventKind::MouseMove, caret(s, l10, 9));
  EXPECT(s.rt.stats.paint.damage_px > 0 && s.rt.stats.paint.damage_px <= line_px);
  // Onto the next line: the two lines.
  mouse(s, EventKind::MouseMove, caret(s, l11, 4));
  EXPECT(s.rt.stats.paint.damage_px > 0 && s.rt.stats.paint.damage_px <= 2 * line_px);
  // A move that changes nothing paints nothing.
  u64 frames = s.rt.stats.frame;
  mouse(s, EventKind::MouseMove, caret(s, l11, 4));
  EXPECT(s.rt.stats.frame == frames || s.rt.stats.paint.damage_px == 0);
  mouse(s, EventKind::MouseUp, caret(s, l11, 4));
  EXPECT(selected(s, "e 02 of the selectable text\n"
                     "line 03 of the selectable text\nline 04 of the selectable text\n"
                     "line 05 of the selectable text\nline 06 of the selectable text\n"
                     "line 07 of the selectable text\nline 08 of the selectable text\n"
                     "line 09 of the selectable text\nline 10 of the selectable text\nline"));
}

TEST(static_selection_steady_drag_allocates_nothing) {
  Screen s({.viewport = {400, 600}});
  route(s);
  s.mount(ManyLines);
  Element* l2 = s.get_by_text("line 02 of the selectable text");
  REQUIRE(l2);
  V2 from = caret(s, l2, 3);
  V2 to[4];
  Element* near = s.get_by_text("line 12 of the selectable text");
  Element* far = s.get_by_text("line 18 of the selectable text");
  REQUIRE(near && far);
  for (u32 i = 0; i < 4; i++) to[i] = caret(s, i % 2 ? near : far, 4 + i);
  mouse(s, EventKind::MouseMove, from);
  mouse(s, EventKind::MouseDown, from);
  auto move = [&](V2 p) {
    platform::Event e = {.kind = EventKind::MouseMove, .pos = p, .time = s.clock};
    s.rt.input(e);
    s.rt.frame(nullptr);
  };
  for (u32 i = 0; i < 8; i++) move(to[i % 4]);  // warm: shaped lines, scratch arrays, display list
  u64 a0 = heap_alloc_count();
  for (u32 i = 0; i < 64; i++) move(to[i % 4]);
  u64 allocs = heap_alloc_count() - a0;
  EXPECT_EQ(allocs, 0u);
  mouse(s, EventKind::MouseUp, to[3]);
  EXPECT(s.selected_text().len() > 0);
}

TEST(static_selection_highlight_pixels) {
  Screen s({.viewport = {300, 100}, .pixels = true});
  route(s);
  s.mount(+[]() {
    return div("bg-white p-4", div("select-text text-black", txt("", "highlight me")->test_id("t")));
  });
  Element* t = s.get_by_test_id("t");
  REQUIRE(t);
  Rect b = s.box(t);
  Rect c = text::text_caret_rect(s.rt.text_of(t), {0});
  i32 x = (i32)(b.x0 + 1), y = (i32)(b.y0 + c.y0 + 1);
  Color before = s.pixel(x, y);
  REQUIRE(s.select_text(t, 0, 9));
  Color after = s.pixel(x, y);
  EXPECT(!(before == after));
  REQUIRE(s.select_text(t, 10, 12));
  EXPECT(s.pixel(x, y) == before);  // the old highlight is gone
}

TEST(static_selection_misuse_is_reported) {
  Screen s;
  route(s);
  s.mount(+[]() {
    return div("", div("select-text h-10 w-20", el(Tag::Input, ""))->tab_index(0)->test_id("empty"),
                  div("select-text", txt("", "text"))->tab_index(0)->test_id("full"));
  });
  u32 before = detail::g_static_selection_misuses;
  s.focus(s.get_by_test_id("full"));
  s.key(Key::A, kCmd);
  EXPECT_EQ(detail::g_static_selection_misuses, before);
  s.focus(s.get_by_test_id("empty"));
  s.key(Key::A, kCmd);  // select-text on a box without text
  EXPECT_EQ(detail::g_static_selection_misuses, before + 1);
  EXPECT(s.selected_text().str() == "text");
  // The Screen helper reports ranges outside selectable text.
  Screen t;
  t.mount(+[]() { return div("", txt("", "plain")->test_id("p")); });
  EXPECT(!t.select_text(t.get_by_test_id("p"), 0, 2));
  EXPECT(t.errors > 0);
  t.on_error = [](const char*) {};
}

// #200's positioned glyph cache replays plain text. Selected glyphs carry a span, which bypasses
// the replay; the highlight rectangles are separate quads. Neither may be dropped by a repaint.
TEST(static_selection_highlight_survives_glyph_replay) {
  Screen s({.viewport = {300, 100}});
  route(s);
  s.mount(+[]() {
    return div("bg-white p-4 select-text text-black", txt("", "highlight these words")->test_id("t"),
                  txt("", "plain neighbor")->test_id("n"));
  });
  Element* t = s.get_by_test_id("t");
  Element* n = s.get_by_test_id("n");
  REQUIRE(t && n);
  bool active = s.rt.text_input.window_active;
  Color bg = platform_selection_background(active), fg = platform_selection_foreground(t->style->text.color, active);
  REQUIRE(!(fg == t->style->text.color));
  struct Count {
    u32 rects = 0, glyphs = 0;
    f32 x0 = 1e9f;
  };
  auto paint = [&] {
    s.rt.repaint();
    s.rt.frame(nullptr);
    Count c;
    for (const gpu::Quad& q : s.rt.dl.quads) {
      if (q.kind == gpu::QuadRect && q.color == bg) {
        c.rects++;
        c.x0 = min(c.x0, q.x0);
      }
      c.glyphs += q.kind == gpu::QuadGlyph && q.color == fg;
    }
    return c;
  };
  paint();
  Count none = paint();
  REQUIRE(t->text_layout && ui::positioned_cache(t->text_layout));  // the plain text replays
  EXPECT_EQ(none.rects, 0u);
  EXPECT_EQ(none.glyphs, 0u);
  REQUIRE(s.select_text(t, 0, 9));  // "highlight"
  Count a = paint();
  EXPECT(a.rects >= 1);
  EXPECT_EQ(a.glyphs, 9u);
  Count b = paint();  // the same selection again: the neighbor replays, the highlight stays
  EXPECT_EQ(b.rects, a.rects);
  EXPECT_EQ(b.glyphs, 9u);
  EXPECT_EQ(b.x0, a.x0);
  EXPECT(n->text_layout && ui::positioned_cache(n->text_layout));
  u64 a0 = heap_alloc_count();
  for (u32 i = 0; i < 8; i++) {
    Count c = paint();
    EXPECT(c.glyphs == 9u && c.rects == a.rects);
  }
  EXPECT_EQ(heap_alloc_count() - a0, 0u);
  REQUIRE(s.select_text(t, 10, 15));  // "these"
  Count m = paint();
  EXPECT_EQ(m.glyphs, 5u);
  EXPECT(m.rects >= 1 && m.x0 > a.x0);
  REQUIRE(s.select_text(t, 3, 3));  // collapsed: nothing painted, the plain replay again
  Count cleared = paint();
  EXPECT_EQ(cleared.rects, 0u);
  EXPECT_EQ(cleared.glyphs, 0u);
}

static u32 g_long_rows = 0;
static Node* LongText() {
  return div("h-[400px] overflow-y-auto select-text", repeat(g_long_rows, [&](u32 i) {
    return div("h-5", txt("", fmt("line %05u of the long selectable text", i)));
  }))->test_id("long");
}

// ---------------------------------------------------------------------------------------------
// Review of 7d72137e

// The Text leaf of el (el itself, or its first descendant leaf).
static Element* leaf_of(Element* el) {
  while (el && el->tag != Tag::Text) el = el->first;
  return el;
}

static const char* const kWords[] = {"alpha", "bravo", "charlie", "delta", "echo", "foxtrot", "golf"};
static VirtualListHandle g_log;
static bool g_recycle = true;
static Node* Messages() {
  g_log = use_virtual_list();
  return div("p-4 select-text", VirtualList({.count = 200, .recycle = g_recycle, .row = [](u32 i) {
    return div("h-5", txt("", fmt("message %03u says %s", i, kWords[i % 7])));
  }, .row_height = 20, .classes = "h-[100px] w-[300px]", .handle = g_log}));
}

// Recycled rows show another item in the same elements: a selection in them must not follow.
TEST(static_selection_recycled_row_drops_the_selection) {
  g_recycle = true;
  Screen s({.viewport = {400, 300}});
  route(s);
  s.mount(Messages);
  Element* row = s.get_by_text("message 003 says delta");
  Element* leaf = leaf_of(row);
  REQUIRE(leaf && g_log.scroller());
  clicks(s, caret(s, leaf, 9), 2);
#if IW_OS_WINDOWS
  REQUIRE(selected(s, "003 "));
#else
  REQUIRE(selected(s, "003"));
#endif
  for (u32 i = 0; i < 60 && s.query_by_text("message 003 says delta"); i++) s.wheel(g_log.scroller(), {0, -1});
  REQUIRE(!s.query_by_text("message 003 says delta"));
  REQUIRE(leaf->text != Str("message 003 says delta"));  // the element shows another message now
  EXPECT(selected(s, ""));
  u32 a, b;
  EXPECT(!static_selection::range(&s.doc, leaf, &a, &b));
  s.clipboard.clear();
  s.clipboard.append("kept");
  s.key(Key::C, kCmd);
  EXPECT(s.clipboard.str() == "kept");
  g_log = {};
}

TEST(static_selection_recycled_anchor_ends_the_auto_scroll_drag) {
  g_recycle = true;
  Screen s({.viewport = {400, 300}});
  route(s);
  s.mount(Messages);
  Element* sc = g_log.scroller();
  Element* leaf = leaf_of(s.get_by_text("message 001 says bravo"));
  REQUIRE(sc && leaf);
  Rect box = s.box(sc);
  V2 from = caret(s, leaf, 9), below = {from.x, box.y1 + 30};
  mouse(s, EventKind::MouseMove, from);
  mouse(s, EventKind::MouseDown, from);
  mouse(s, EventKind::MouseMove, below);
  for (u32 i = 0; i < 40 && leaf->text == Str("message 001 says bravo"); i++) s.advance(100);
  REQUIRE(leaf->text != Str("message 001 says bravo"));  // auto-scroll recycled the anchor's row
  String text = s.selected_text();
  EXPECTF(!text.len(), "selected \"%.*s\"", (int)min<usize>(text.len(), 40), text.c_str());
  const static_selection::State* st = static_selection::peek(&s.doc);
  EXPECT(st && !st->drag && !st->root);
  mouse(s, EventKind::MouseUp, below);
  g_log = {};
}

TEST(static_selection_survives_scrolling_that_keeps_its_row) {
  for (int recycle = 0; recycle < 2; recycle++) {
    g_recycle = recycle;
    Screen s({.viewport = {400, 300}});
    route(s);
    s.mount(Messages);
    Element* leaf = leaf_of(s.get_by_text("message 003 says delta"));
    REQUIRE(leaf);
    clicks(s, caret(s, leaf, 9), 2);
    String before = s.selected_text();
    REQUIRE(before.len());
    s.wheel(g_log.scroller(), {0, -1});
    REQUIRE(g_log.scroller()->scroll().y > 0);
    REQUIRE(s.query_by_text("message 003 says delta") && leaf->text == Str("message 003 says delta"));
    EXPECTF(s.selected_text().str() == before.str(), "recycle=%d", recycle);
    g_log = {};
  }
}

// A recycling list whose items the test changes: rows show "message ID says WORD" (group headers
// "group X header" with g_feed_groups), keyed by id with g_feed_keyed.
static u32 g_feed[256];
static u32 g_feed_len = 0, g_feed_version = 0;
static bool g_feed_keyed = false, g_feed_groups = false;
static u32 g_feed_pending = ~0u;  // the id keyed (u64)-1 (an unsent message)
static StateHandle<u32> g_feed_tick;
static Node* Feed() {
  g_feed_tick = use_state<u32>(0);
  g_log = use_virtual_list();
  VirtualListProps p;
  p.count = g_feed_len;
  p.recycle = true;
  p.row = [](u32 i) {
    u32 id = g_feed[i];
    if (g_feed_groups && id % 10 == 0) return div("h-5", txt("", fmt("group %c header", 'A' + id / 10)));
    return div("h-5", txt("", fmt("message %03u says %s", id, kWords[id % 7])));
  };
  if (g_feed_keyed) p.key = [](u32 i) -> u64 { return g_feed[i] == g_feed_pending ? ~0ull : g_feed[i]; };
  if (g_feed_groups) p.group_header = [](u32 i) -> u32 { return i / 10 * 10; };
  p.row_height = 20;
  p.version = g_feed_version;
  p.classes = "h-[100px] w-[300px]";
  p.handle = g_log;
  return div("p-4 select-text", VirtualList(p));
}

static void feed(u32 n, bool keyed, bool groups = false) {
  g_feed_len = n;
  for (u32 i = 0; i < n; i++) g_feed[i] = i;
  g_feed_keyed = keyed;
  g_feed_groups = groups;
  g_feed_version = 0;
  g_feed_pending = ~0u;
}

// The app's data changed (splice: told the list about rows inserted or removed).
static void feed_changed(Screen& s) {
  g_feed_version++;
  g_feed_tick.set(g_feed_tick.get() + 1);
  s.act();
}

// Removes `removed` ids at `at` and inserts ids from 200 up.
static void feed_splice(Screen& s, u32 at, u32 removed, u32 inserted, bool render = true) {
  memmove(g_feed + at + inserted, g_feed + at + removed, (g_feed_len - at - removed) * sizeof(u32));
  for (u32 k = 0; k < inserted; k++) g_feed[at + k] = 200 + k;
  g_feed_len = g_feed_len - removed + inserted;
  g_log.splice(at, removed, inserted);
  if (render) feed_changed(s);
}

static Element* message(Screen& s, u32 id) {
  char buf[48];
  int n = snprintf(buf, sizeof buf, "message %03u says %s", id, kWords[id % 7]);
  return leaf_of(s.query_by_text(Str(buf, (usize)n)));
}

// A splice inside the rendered rows: the rows below it show other items in the same elements.
TEST(static_selection_splice_in_the_window_drops_the_rebound_row) {
  for (int keyed = 0; keyed < 2; keyed++) {
    feed(100, keyed);
    Screen s({.viewport = {400, 300}});
    route(s);
    s.mount(Feed);
    Element* leaf = message(s, 3);
    REQUIRE(leaf);
    REQUIRE(s.select_text(leaf, 17, 22));
    REQUIRE(selected(s, "delta"));
    feed_splice(s, 1, 1, 0);
    REQUIRE(leaf->text == Str("message 004 says echo"));  // the element now shows the next message
    String text = s.selected_text();
    EXPECTF(!text.len(), "keyed=%d: selected \"%s\"", keyed, text.c_str());
    s.clipboard.clear();
    s.clipboard.append("kept");
    s.key(Key::C, kCmd);
    EXPECTF(s.clipboard.str() == "kept", "keyed=%d", keyed);
    g_log = {};
  }
}

// Keyed items prepended by a count change (no splice) and reordered at the same count.
TEST(static_selection_keyed_rows_rebound_by_count_or_order_drop_it) {
  for (int reorder = 0; reorder < 2; reorder++) {
    feed(100, true);
    Screen s({.viewport = {400, 300}});
    route(s);
    s.mount(Feed);
    Element* leaf = message(s, 3);
    REQUIRE(leaf);
    REQUIRE(s.select_text(leaf, 17, 22));
    if (reorder) {
      for (u32 i = 0; i < 5; i++) swap(g_feed[i], g_feed[9 - i]);  // index 3 shows message 006
    } else {
      memmove(g_feed + 20, g_feed, 100 * sizeof(u32));
      for (u32 i = 0; i < 20; i++) g_feed[i] = 200 + i;
      g_feed_len = 120;
    }
    feed_changed(s);
    REQUIRE(leaf->text != Str("message 003 says delta"));
    String text = s.selected_text();
    EXPECTF(!text.len(), "reorder=%d: selected \"%s\"", reorder, text.c_str());
    g_log = {};
  }
}

// The pinned group header is one element showing each group's header in turn.
TEST(static_selection_sticky_header_of_another_group_drops_it) {
  feed(100, false, true);
  Screen s({.viewport = {400, 300}});
  route(s);
  s.mount(Feed);
  Element* content = g_log.scroller() ? g_log.scroller()->first : nullptr;
  Element* pinned = content && content->last != content->first ? leaf_of(content->last) : nullptr;
  REQUIRE(pinned && pinned->text == Str("group A header"));
  REQUIRE(s.select_text(pinned, 6, 7));
  REQUIRE(selected(s, "A"));
  g_log.scroll_to_index(12, ScrollAlign::Start);
  s.act();
  REQUIRE(leaf_of(content->last) == pinned && pinned->text == Str("group B header"));
  String text = s.selected_text();
  EXPECTF(!text.len(), "selected \"%s\"", text.c_str());
  g_log = {};
}

// Rows inserted above the rendered ones (older messages loaded): every rendered row keeps its item,
// and the selection stays. Scrolled down, and at the top.
TEST(static_selection_splice_above_the_window_keeps_it) {
  for (int at_top = 0; at_top < 2; at_top++) {
    for (int keyed = 0; keyed < 2; keyed++) {
      feed(100, keyed);
      Screen s({.viewport = {400, 300}});
      route(s);
      s.mount(Feed);
      u32 id = at_top ? 3 : 45;
      if (!at_top) {
        g_log.scroll_to_index(42, ScrollAlign::Start);
        s.act();
        REQUIRE(g_log.rendered().start > 5);
      }
      Element* leaf = message(s, id);
      REQUIRE(leaf);
      REQUIRE(s.select_text(leaf, 8, 11));
      String before = s.selected_text();
      REQUIRE(before.len());
      feed_splice(s, 0, 0, 5);
      REQUIRE(message(s, id) == leaf);  // the same element shows the same message
      EXPECTF(s.selected_text().str() == before.str(), "at_top=%d keyed=%d: selected \"%s\"", at_top, keyed,
              s.selected_text().c_str());
      g_log = {};
    }
  }
}

// Several splices before one render: a row whose item one of them removed stays removed, whatever
// the later ones insert.
TEST(static_selection_splices_in_one_frame_drop_the_removed_row) {
  static const u32 kLater[] = {1, 2, 5};
  for (u32 later : kLater) {
    feed(100, false);
    Screen s({.viewport = {400, 300}});
    route(s);
    s.mount(Feed);
    Element* leaf = message(s, 3);
    REQUIRE(leaf);
    REQUIRE(s.select_text(leaf, 17, 22));
    feed_splice(s, 3, 1, 0, false);
    feed_splice(s, g_feed_len, 0, later);
    REQUIRE(leaf->text == Str("message 004 says echo"));
    String text = s.selected_text();
    EXPECTF(!text.len(), "then %u inserted: selected \"%s\"", later, text.c_str());
    g_log = {};
  }
}

// (u64)-1 is a key like any other: a row or pinned header that showed it forgets when it shows
// another item.
TEST(static_selection_rows_keyed_all_ones_drop_it_when_rebound) {
  {
    feed(100, true);
    g_feed_pending = 3;
    Screen s({.viewport = {400, 300}});
    route(s);
    s.mount(Feed);
    Element* leaf = message(s, 3);
    REQUIRE(leaf);
    REQUIRE(s.select_text(leaf, 17, 22));
    memmove(g_feed + 20, g_feed, 100 * sizeof(u32));
    for (u32 i = 0; i < 20; i++) g_feed[i] = 200 + i;
    g_feed_len = 120;
    feed_changed(s);
    REQUIRE(leaf->text != Str("message 003 says delta"));
    String text = s.selected_text();
    EXPECTF(!text.len(), "row: selected \"%s\"", text.c_str());
    g_log = {};
  }
  {
    feed(100, true, true);
    g_feed_pending = 0;
    Screen s({.viewport = {400, 300}});
    route(s);
    s.mount(Feed);
    Element* content = g_log.scroller() ? g_log.scroller()->first : nullptr;
    Element* pinned = content && content->last != content->first ? leaf_of(content->last) : nullptr;
    REQUIRE(pinned && pinned->text == Str("group A header"));
    REQUIRE(s.select_text(pinned, 6, 7));
    g_log.scroll_to_index(12, ScrollAlign::Start);
    s.act();
    REQUIRE(leaf_of(content->last) == pinned && pinned->text == Str("group B header"));
    String text = s.selected_text();
    EXPECTF(!text.len(), "pinned header: selected \"%s\"", text.c_str());
    g_log = {};
  }
}

// Painting a long selection orders each painted leaf against its ends once per pass, not by walking
// thousands of siblings per leaf.
TEST(static_selection_paint_orders_leaves_in_bounded_steps) {
  g_long_rows = 2000;
  Screen s({.viewport = {600, 400}});
  route(s);
  s.mount(LongText);
  Element* sc = s.get_by_test_id("long");
  REQUIRE(sc);
  s.blur();
  REQUIRE(s.select_text(s.get_by_text("line 00000 of the long selectable text"), 0, 4));
  s.key(Key::A, kCmd);
  REQUIRE(s.selected_text().len() > 2000u * 30);
  scroll_to(sc, {0, scroll_max(sc).y * 0.5f});
  s.act();
  Element* mid = leaf_of(s.get_by_text("line 01000 of the long selectable text"));
  REQUIRE(mid);
  u64 steps0 = iw_test_selection_order_steps;
  s.rt.repaint();
  s.rt.frame(nullptr);
  u64 steps = iw_test_selection_order_steps - steps0;
  u32 a, b;
  EXPECT(static_selection::range(&s.doc, mid, &a, &b) && a == 0 && b == mid->text.len());
  EXPECTF(steps < g_long_rows, "%llu sibling steps for one repaint", (unsigned long long)steps);
}

// A drag that auto-scrolled a snapped container leaves it on a stop.
TEST(static_selection_auto_scroll_settles_on_a_snap_stop) {
  static const f32 stops[] = {0, 100, 200, 300};
  for (int cancel = 0; cancel < 2; cancel++) {
    Screen s({.viewport = {400, 300}});
    route(s);
    s.mount(Scroller);
    Element* sc = s.get_by_test_id("scroller");
    REQUIRE(sc);
    scroll_snap(&s.doc, sc, {.y = {stops, IW_COUNT(stops)}});
    Rect box = s.box(sc);
    V2 from = caret(s, s.get_by_text("row 0"), 1), below = {from.x + 10, box.y1 + 30};
    mouse(s, EventKind::MouseMove, from);
    mouse(s, EventKind::MouseDown, from);
    mouse(s, EventKind::MouseMove, below);
    s.advance(cancel ? 200 : 100);
    f32 y = sc->scroll().y;
    REQUIRE(y > 0);
    f32 nearest = stops[0];
    for (f32 v : stops) if (fabsf(v - y) < fabsf(nearest - y)) nearest = v;
    REQUIRE(nearest != y);  // between stops
    mouse(s, cancel ? EventKind::MouseCancel : EventKind::MouseUp, below);
    s.advance(1000);
    EXPECTF(sc->scroll().y == nearest, "cancel=%d: rests at %.1f after %.1f (stop %.0f)", cancel, sc->scroll().y, y, nearest);
  }
}

// Over the select-none gutter, a drag goes on to the start of the line under the pointer.
static String g_numbered;
static CodeFile g_numbered_file[1];
TEST(static_selection_drag_over_the_gutter_extends_to_line_starts) {
  g_numbered.clear();
  g_numbered.append("alpha");
  for (u32 i = 2; i <= 200; i++) g_numbered.appendf("\nline %u", i);
  g_numbered_file[0] = {"many.txt", syntax::Lang::Plain, g_numbered.str(), {}};
  Screen s({.viewport = {600, 700}});
  route(s);
  s.mount(CodeBlock, {.files = {g_numbered_file, 1}, .title = "Many", .numbers = true});
  Element* alpha = leaf_of(s.get_by_text("alpha"));
  Element* l5 = leaf_of(s.get_by_text("line 5"));
  REQUIRE(alpha && l5 && l5->parent);
  Element* number = l5->parent->first;
  REQUIRE(number && number != l5 && number->style->user_select == UserSelect::None);
  Element* panel = alpha;
  while (panel && panel->style->user_select != UserSelect::Text) panel = panel->parent;
  REQUIRE(panel);
  V2 from = caret(s, alpha, 2);
  V2 gutter = {s.box(number).x0 + 2, caret(s, l5, 0).y};
  mouse(s, EventKind::MouseMove, from);
  mouse(s, EventKind::MouseDown, from);
  mouse(s, EventKind::MouseMove, gutter);
  EXPECT(selected(s, "pha\nline 2\nline 3\nline 4\n"));
  // Below the panel, still over the gutter: the selection grows with the rows scrolled in.
  usize len = s.selected_text().len();
  mouse(s, EventKind::MouseMove, {gutter.x, s.box(panel).y1 + 30});
  s.advance(48);
  EXPECT(panel->scroll().y > 0);
  String text = s.selected_text();
  EXPECTF(text.len() > len + 100, "selected %zu bytes, %zu before", text.len(), len);
  EXPECT(ends_with(text.str(), "\n"));  // up to the start of a line
  mouse(s, EventKind::MouseUp, {gutter.x, s.box(panel).y1 + 30});
  g_numbered_file[0] = {};
}

TEST(static_selection_bench_10k_line_drag_and_copy) {
  // A drag whose anchor is 10k lines above the pointer, in a plain scroller: per move (event + frame)
  // time, damage and allocations, then Ctrl+C of the whole range.
  g_long_rows = IW_DEBUG ? 1000 : 10000;
  Screen s({.viewport = {600, 400}});
  route(s);
  s.mount(LongText);
  Element* sc = s.get_by_test_id("long");
  REQUIRE(sc);
  V2 from = caret(s, s.get_by_text("line 00000 of the long selectable text"), 2);
  mouse(s, EventKind::MouseMove, from);
  mouse(s, EventKind::MouseDown, from);
  scroll_to(sc, {0, scroll_max(sc).y});
  s.act();
  REQUIRE(sc->scroll().y > 0);
  String near_label, far_label;
  near_label.appendf("line %05u of the long selectable text", g_long_rows - 3);
  far_label.appendf("line %05u of the long selectable text", g_long_rows - 9);
  V2 to[2] = {caret(s, s.get_by_text(near_label.str()), 6), caret(s, s.get_by_text(far_label.str()), 9)};
  auto move = [&](V2 p) {
    platform::Event e = {.kind = EventKind::MouseMove, .pos = p, .time = s.clock};
    s.rt.input(e);
    s.rt.frame(nullptr);
  };
  for (u32 i = 0; i < 8; i++) move(to[i % 2]);
  constexpr u32 kRuns = IW_DEBUG ? 1 : 9, reps = IW_DEBUG ? 20 : 200;
  f64 best = 1e30;
  u64 allocs = 0, damage = 0;
  for (u32 run = 0; run < kRuns; run++) {
    u64 a0 = heap_alloc_count(), t0 = time_ns();
    for (u32 i = 0; i < reps; i++) {
      move(to[i % 2]);
      damage += s.rt.stats.paint.damage_px;
    }
    best = min(best, (f64)(time_ns() - t0) * 1e-3 / reps);
    allocs += heap_alloc_count() - a0;
  }
  EXPECT_EQ(allocs, 0u);
  mouse(s, EventKind::MouseUp, to[1]);
  f64 copy_best = 1e30;
  u64 copy_allocs = 0;
  for (u32 run = 0; run < kRuns; run++) {
    s.clipboard.clear();
    u64 a0 = heap_alloc_count(), t0 = time_ns();
    platform::Event down = {.kind = EventKind::KeyDown, .mods = kCmd, .key = Key::C, .time = s.clock};
    s.rt.input(down);
    copy_best = min(copy_best, (f64)(time_ns() - t0) * 1e-6);
    copy_allocs = heap_alloc_count() - a0;
    platform::Event up = {.kind = EventKind::KeyUp, .mods = kCmd, .key = Key::C, .time = s.clock};
    s.rt.input(up);
  }
  EXPECT(starts_with(s.clipboard.str(), "ne 00000 of the long selectable text\nline 00001"));
  usize lines = 0;
  for (char c : s.clipboard.str()) lines += c == '\n';
  EXPECT_EQ(lines, (usize)g_long_rows - 9);
  if (test::verbose())
    printf("  drag over %u lines: %.2f us per move (event + frame), damage %.1f kpx per move, %llu heap allocations "
           "in %u moves; Ctrl+C of %zu bytes: %.3f ms, %llu heap allocations\n",
           g_long_rows, best, (f64)damage / (kRuns * reps) * 1e-3, (unsigned long long)allocs, kRuns * reps,
           s.clipboard.len(), copy_best, (unsigned long long)copy_allocs);
  // Select All, scrolled to the middle of the selection: each repaint orders the painted leaves.
  s.key(Key::A, kCmd);
  REQUIRE(s.selected_text().len() > (usize)g_long_rows * 30);
  scroll_to(sc, {0, scroll_max(sc).y * 0.5f});
  s.act();
  auto repaint = [&] {
    s.rt.repaint();
    s.rt.frame(nullptr);
  };
  for (u32 i = 0; i < 4; i++) repaint();
  f64 paint_best = 1e30;
  u64 steps = 0, paint_allocs = 0;
  constexpr u32 paints = IW_DEBUG ? 5 : 50;
  for (u32 run = 0; run < kRuns; run++) {
    u64 a0 = heap_alloc_count(), s0 = iw_test_selection_order_steps, t0 = time_ns();
    for (u32 i = 0; i < paints; i++) repaint();
    paint_best = min(paint_best, (f64)(time_ns() - t0) * 1e-3 / paints);
    steps = (iw_test_selection_order_steps - s0) / paints;
    paint_allocs += heap_alloc_count() - a0;
  }
  EXPECT_EQ(paint_allocs, 0u);
  if (test::verbose())
    printf("  full repaint of a %u-line selection scrolled to its middle: %.1f us, %llu sibling order steps, "
           "%llu heap allocations in %u repaints\n",
           g_long_rows, paint_best, (unsigned long long)steps, (unsigned long long)paint_allocs, kRuns * paints);
}

TEST(static_selection_idle_runtime_skips_state_and_paint) {
  static StateHandle<bool> g_show_selectable;
  Screen s({.viewport = {400, 200}});
  route(s);
  u64 paints0 = iw_test_static_selection_paints;
  s.mount(+[]() {
    g_show_selectable = use_state(true);
    return div("p-4 flex flex-col gap-2",
                  txt("", "Plain static row")->test_id("plain"),
                  g_show_selectable.get()
                      ? div("select-text", txt("", "Selectable hello world")->test_id("sel"))
                      : nullptr);
  });
  // Without any static selection or drag, State is not allocated and draw_text skips static_selection::paint.
  EXPECT(!static_selection::peek(&s.doc));
  EXPECT_EQ(iw_test_static_selection_paints - paints0, 0ull);

  paints0 = iw_test_static_selection_paints;
  for (u32 i = 0; i < 4; i++) {
    s.rt.repaint();
    s.rt.frame(nullptr);
  }
  EXPECT(!static_selection::peek(&s.doc));
  EXPECT_EQ(iw_test_static_selection_paints - paints0, 0ull);

  // Clicking plain text allocates no static selection state and keeps paint gated off.
  Element* plain = s.get_by_test_id("plain");
  REQUIRE(plain);
  Rect pb = s.box(plain);
  mouse(s, EventKind::MouseDown, {(pb.x0 + pb.x1) * 0.5f, (pb.y0 + pb.y1) * 0.5f});
  mouse(s, EventKind::MouseUp, {(pb.x0 + pb.x1) * 0.5f, (pb.y0 + pb.y1) * 0.5f});
  EXPECT(!static_selection::peek(&s.doc));
  paints0 = iw_test_static_selection_paints;
  s.rt.repaint();
  s.rt.frame(nullptr);
  EXPECT_EQ(iw_test_static_selection_paints - paints0, 0ull);

  // Programmatic selection activates highlight painting; clearing gates it off again.
  Element* sel = s.get_by_test_id("sel");
  REQUIRE(sel);
  REQUIRE(s.select_text(sel, 0, 10));
  EXPECT(selected(s, "Selectable"));
  paints0 = iw_test_static_selection_paints;
  s.rt.repaint();
  s.rt.frame(nullptr);
  EXPECT(iw_test_static_selection_paints - paints0 > 0);

  // Collapsed anchor keeps no painted highlight, while Shift+click still extends from it.
  REQUIRE(static_selection::select(s.rt, {sel, 2}, {sel, 2}));
  paints0 = iw_test_static_selection_paints;
  s.rt.repaint();
  s.rt.frame(nullptr);
  EXPECT_EQ(iw_test_static_selection_paints - paints0, 0ull);
  V2 end_pt = caret(s, sel, 10);
  clicks(s, end_pt, 1, platform::ModShift);
  EXPECT(selected(s, "lectable"));
  paints0 = iw_test_static_selection_paints;
  s.rt.repaint();
  s.rt.frame(nullptr);
  EXPECT(iw_test_static_selection_paints - paints0 > 0);

  // Clicking outside clears the selection and re-gates draw_text.
  mouse(s, EventKind::MouseDown, {(pb.x0 + pb.x1) * 0.5f, (pb.y0 + pb.y1) * 0.5f});
  mouse(s, EventKind::MouseUp, {(pb.x0 + pb.x1) * 0.5f, (pb.y0 + pb.y1) * 0.5f});
  EXPECT(selected(s, ""));
  paints0 = iw_test_static_selection_paints;
  s.rt.repaint();
  s.rt.frame(nullptr);
  EXPECT_EQ(iw_test_static_selection_paints - paints0, 0ull);

  // Direct set() and unmount clearing also keep the paint gate in sync.
  REQUIRE(static_selection::set(&s.doc, {sel, 0}, {sel, 5}));
  paints0 = iw_test_static_selection_paints;
  s.rt.repaint();
  s.rt.frame(nullptr);
  EXPECT(iw_test_static_selection_paints - paints0 > 0);
  g_show_selectable.set(false);
  s.act();
  EXPECT(selected(s, ""));
  paints0 = iw_test_static_selection_paints;
  s.rt.repaint();
  s.rt.frame(nullptr);
  EXPECT_EQ(iw_test_static_selection_paints - paints0, 0ull);
}

}  // namespace iw::ui::test_static_selection
