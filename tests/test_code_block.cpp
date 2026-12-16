#include "test.h"
#include "text/text_layout.h"
#include "ui/testing.h"
#include "ui/components/code_block.h"
#include "ui/components/bubble.h"
#include "ui/components/button.h"
#include "ui/components/message.h"
#include "ui/components/trace.h"

namespace iw::ui::test_code_block {
using testing::Role;
using testing::Screen;
constexpr u32 marked[] = {1};
constexpr CodeFile files[] = {{"data.json", syntax::Lang::Json, "{\"key\": true}", {marked, 1}},
                              {"data.py", syntax::Lang::Python, "print(7)\r\n", {}}};
Node* Fixture() { return CodeBlock({{files, 2}, "Example", true}); }

// Inspect the mounted declarations, not the window selection implementation.
static Element* selection_boundary(Element* e) {
  while (e && e->style->user_select == UserSelect::Auto) e = e->parent;
  return e;
}

TEST(component_selection_code_and_gutters) {
  Screen s;
  static constexpr CodeFile sample[] = {{"source.py", syntax::Lang::Python, "one\ntwo", {marked, 1}}, files[0]};
  s.mount(CodeBlock, {.files = {sample, 2}, .title = "Example", .numbers = true});
  Element* panel = s.get_by_role(Role::TabPanel);
  REQUIRE(panel && panel->first);
  EXPECT_EQ(panel->style->user_select, UserSelect::Text);
  u32 rows = 0;
  for (Element* row = panel->first->first; row; row = row->next) {
    REQUIRE(row->first && row->last && row->first != row->last);
    EXPECT_EQ(row->first->style->user_select, UserSelect::None);
    EXPECT(selection_boundary(row->last) == panel);
    ++rows;
  }
  EXPECT_EQ(rows, 2u);
}

TEST(component_selection_nested_bubble_controls) {
  using namespace components;
  Screen s;
  s.mount(+[]() -> Node* {
    return Bubble({}, BubbleContent({}, txt("", "Review this"), Fixture()),
                  BubbleReactions({}, txt("", "+2"),
                                  Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::Xs}, "Yes, run it"),
                                  Button({.as = Tag::A}, "Details")->attr("href", "#details")))->test_id("bubble");
  });
  Element* bubble = s.get_by_test_id("bubble");
  Element* panel = s.get_by_role(Role::TabPanel);
  REQUIRE(bubble && panel);
  EXPECT(selection_boundary(s.get_by_text("Review this")) == bubble);
  EXPECT(selection_boundary(s.get_by_text("+2")) == bubble);
  EXPECT(selection_boundary(s.get_by_text(files[0].source)) == panel);
  Element* controls[] = {s.get_by_text("Example"), s.get_by_text(files[0].filename),
                         s.get_by_role(Role::Tab, "JSON"), s.get_by_role(Role::Button, "Copy code"),
                         s.get_by_role(Role::Button, "Yes, run it"), s.get_by_role(Role::Link, "Details")};
  for (Element* control : controls) {
    Element* boundary = selection_boundary(control);
    REQUIRE(boundary);
    EXPECT_EQ(boundary->style->user_select, UserSelect::None);
  }
}

TEST(component_selection_conversation_and_trace) {
  using namespace components;
  Screen s;
  s.mount(+[]() -> Node* {
    return MessageGroup({},
        Message({}, MessageContent({}, "message body"))->test_id("message"),
        Bubble({}, BubbleContent({}, "bubble body"))->test_id("bubble"),
        Trace({}, TraceLine({}, TraceTitle({}, "trace title"),
                               TraceDescription({.classes = "select-none"}, "excluded")))->test_id("trace"),
        txt("", "outside"));
  });
  struct Region { Str id, text; };
  constexpr Region regions[] = {{"message", "message body"}, {"bubble", "bubble body"}, {"trace", "trace title"}};
  for (const Region& region : regions) {
    Element* root = s.get_by_test_id(region.id);
    Element* child = s.get_by_text(region.text);
    REQUIRE(root && child && child != root);
    EXPECT_EQ(root->style->user_select, UserSelect::Text);
    EXPECT(selection_boundary(child) == root);
  }
  Element* excluded = selection_boundary(s.get_by_text("excluded"));
  REQUIRE(excluded);
  EXPECT_EQ(excluded->style->user_select, UserSelect::None);
  Element* outside = s.get_by_text("outside");
  REQUIRE(outside);
  EXPECT(!selection_boundary(outside));
}

TEST(code_block_index_strip) {
  for (int dark = 0; dark < 2; dark++) {
    Screen s({.viewport = {360, 140}, .pixels = true});
    s.rt.theme.set_mode(dark ? ThemeMode::Dark : ThemeMode::Light);
    s.mount(+[]() -> Node* {
      static constexpr CodeFile page[] = {
          {"entry.json", syntax::Lang::Json, "{\n  \"index\": 12\n}", {marked, 1}}, files[1]};
      return div("bg-background p-3", CodeBlock({{page, 2}, "Ledger", true}));
    });
    auto* json = s.get_by_role(Role::Tab, "JSON");
    auto* python = s.get_by_role(Role::Tab, "Python");
    REQUIRE(json && python);
    auto rule = [&](Element* tab) {
      Rect r = s.box(tab);
      return s.pixel((i32)r.x0 + 3, (i32)r.y1 - 1);
    };
    Color active = rule(json), inactive = rule(python);
    EXPECT(active != inactive);
    EXPECT(active == json->style->border_color[SideBottom]);
    s.click(python);
    EXPECT(rule(python) == active && rule(json) == inactive);
    s.click(s.get_by_role(Role::Button, "Copy code"));
    EXPECT_EQ(s.clipboard.str(), files[1].source);
  }
}

TEST(code_block_tabs_clipboard_and_feedback) {
  Screen s({.pixels = true});
  s.mount(Fixture);
  auto* copy = s.get_by_role(Role::Button, "Copy code");
  REQUIRE(copy);
  s.click(copy);
  EXPECT_EQ(s.clipboard.str(), files[0].source);
  EXPECT(s.query_by_role(Role::Button, "Copied"));
  s.advance(2100);
  EXPECT(s.query_by_role(Role::Button, "Copy code"));
  auto* tab = s.get_by_role(Role::Tab, "JSON");
  REQUIRE(tab);
  s.click(tab);
  s.key(platform::Key::Right);
  EXPECT(s.query_by_text("data.py"));
  auto* code = s.get_by_text("print(7)");
  REQUIRE(code);
  if (code->tag != Tag::Text) code = code->first;
  REQUIRE(code && code->text_runs());
  EXPECT(code->text_runs()->len >= 2u);
  EXPECT(!code->first);
  s.click(s.get_by_role(Role::Button, "Copy code"));
  EXPECT_EQ(s.clipboard.str(), files[1].source);
  s.advance(2100);
  u64 allocs = heap_alloc_count();
  u64 frame = s.doc.frame;
  s.advance(3000);
  EXPECT_EQ(s.doc.frame, frame);
  EXPECT_EQ(heap_alloc_count(), allocs);
}
#if IW_DEBUG
TEST(code_block_diagnoses_zero_based_marks) {
  constexpr u32 bad[]={0,2};
  const CodeFile bad_files[]={{"example.py",syntax::Lang::Python,"a\nb",{bad,2}},files[0]};
  Screen s;
  s.mount(CodeBlock,{.files={bad_files,2}});
  auto* panel=s.get_by_role(Role::TabPanel);
  REQUIRE(panel && panel->first && panel->first->first && panel->first->last);
  EXPECT(panel->first->first->style==panel->first->last->style);
}
#endif
Node* Ink() {
  static constexpr text::ColorRun r[] = {{0, 3, rgb(0x981919), rgb(0xd5ff92)}};
  return txt("font-mono text-2xl text-foreground", "MMM", {r, 1});
}
Node* ScratchInk() {
  text::ColorRun scratch{0,1,rgb(0x654321),{}};
  auto* a = txt("","A",{&scratch,1});
  scratch.light = rgb(0xaabbcc);
  auto* b = txt("","B",{&scratch,1});
  return div("",a,b);
}
TEST(code_runs_snapshot_render_input) {
  Screen s;
  s.mount(ScratchInk);
  Element* a = s.doc.root->first->first;
  REQUIRE(a && a->text_runs());
  EXPECT(a->text_runs()->data()[0].light == rgb(0x654321));
}
Node* Scroller() {
  return div("h-24 w-32 overflow-auto",div("h-96 w-96","wide"))->tab_index(0)->role("region");
}
TEST(code_runs_region_builder_and_invalid_ranges) {
  Screen s;
  s.mount(+[]() -> Node* {
    auto* good=txt_region_runs("","42",1,[](auto runs){runs[0]={0,2,rgb(0x123456),{}};});
#if IW_DEBUG
    text::ColorRun bad{0,3,rgb(0x123456),{}};
    return div("",good,txt("","ox",{&bad,1}));
#else
    return div("",good);
#endif
  });
  auto* good=s.doc.root->first->first;
  REQUIRE(good && good->text_runs());
  EXPECT_EQ(good->text_runs()->data()[0].to,2u);
#if IW_DEBUG
  auto* bad=good->next;
  REQUIRE(bad);
  EXPECT(!bad->text_runs());
#endif
}
TEST(code_keyboard_scroll_defaults) {
  Screen s;
  s.mount(Scroller);
  auto* el = s.get_by_text("wide");
  while (el && !el->scroll_size().y) el=el->parent;
  while (el && el->scroll_size().y <= el->rect.h()) el=el->parent;
  REQUIRE(el);
  s.focus(el);
  using platform::Key;
  s.key(Key::Right);
  EXPECT(el->scroll().x > 0);
  s.key(Key::Left);
  EXPECT_EQ(el->scroll().x,0.f);
  s.key(Key::PageDown); f32 page=el->scroll().y;
  EXPECT(page>40);
  s.key(Key::Down); EXPECT(el->scroll().y>page);
  s.key(Key::Up); EXPECT_EQ(el->scroll().y,page);
  s.key(Key::PageUp); EXPECT_EQ(el->scroll().y,0.f);
  s.key(Key::End); EXPECT(el->scroll().y>page);
  s.key(Key::Home); EXPECT_EQ(el->scroll().y,0.f);
}
static CodeFile edit_files[2];
static StateHandle<u32> edit_version;
Node* Large() {
  edit_version = use_state(0u);
  return CodeBlock({{edit_files+(edit_version.get()&1),1},"File",true});
}
TEST(code_block_large_component_edit) {
  String a,b;
  for (u32 i=0;i<10000;i++) {
    if (i) a.append('\n');
    a.append("int n = 0;");
  }
  b.append(a.str()); b.buf[10*11+8]='1';
  edit_files[0]={"large.cpp",syntax::Lang::Cpp,a.str(),{}};
  edit_files[1]={"large.cpp",syntax::Lang::Cpp,b.str(),{}};
  Screen s;
  s.mount(Large);
  u64 begin=0,elapsed=0,allocs=0;
  u32 touched=0; u64 bytes=0;
  for (u32 i=1;i<=32;i++) {
    if (i==5) {begin=time_ns(); allocs=heap_alloc_count();}
    edit_version.set(i);
    s.ui.render();
    touched=max(touched,s.ui.stats().touched); bytes=max(bytes,s.ui.stats().node_bytes);
  }
  elapsed=time_ns()-begin;
  EXPECT(touched && touched<32 && bytes<16384);
  EXPECT_EQ(heap_alloc_count(),allocs);
  if (test::verbose()) printf("  10k component: %u elements, %llu bytes, %.2f us/edit\n",touched,
                              (unsigned long long)bytes,elapsed/28000.);
  edit_version.set(33); s.act();
  EXPECT(s.query_by_text("int n = 1;",testing::Match::Substring));
}

TEST(code_block_keeps_long_lines_and_scrolls_both_axes) {
  Screen s({.viewport = {320, 420}, .pixels = true});
  String source;
  for (u32 n = 0; n < 48; n++) {
    source.append("const message = 'One very long line stays unwrapped when the panel is narrower than the source.';\n");
  }
  CodeFile pages[] = {{"long.js", syntax::Lang::JavaScript, source.str(), {marked, 1}}, files[1]};
  s.mount(CodeBlock, {{pages, 2}, {}, true});
  auto* panel = s.get_by_role(Role::TabPanel);
  REQUIRE(panel && panel->first && panel->first->first && panel->first->first->next);
  auto* line = panel->first->first;
  EXPECT(line->style != line->next->style);
  REQUIRE(line->first && line->last && line->first != line->last);
  EXPECT_EQ(line->first->text, " 1");
  EXPECT(!line->last->first && line->last->text_runs());
  EXPECT(panel->scroll_size().x > panel->rect.w());
  EXPECT(panel->scroll_size().y > panel->rect.h());
  EXPECT_EQ(panel->style->scroll_fade, (u8)(1u << SideRight));
  EXPECT(!panel->next);
  auto fade_quads = [&]() { return s.rt.dl.gradients.len; };
  EXPECT_EQ(fade_quads(), 1u);
  EXPECT_EQ(s.box(panel).y0,s.box(line).y0);
  // Hovering exposes the vertical scrollbar on top of the right-edge fade: uniform thumb color
  // down to the last line (never washed out at top / darker at bottom).
  s.hover(panel);
  scroll_to(panel, {0.f, panel->scroll_size().y});
  s.act();
  Rect pb = s.box(panel);
  i32 thumb_x = (i32)pb.x1 - 3;
  Color thumb_mid = s.pixel(thumb_x, (i32)pb.y1 - 40);
  Color thumb_last_line = s.pixel(thumb_x, (i32)pb.y1 - 12);
  EXPECT(thumb_mid == thumb_last_line);
  scroll_to(panel, {0.f, 0.f});
  s.act();
  scroll_to(panel,{panel->scroll_size().x,0}); s.act();
  EXPECT_EQ(fade_quads(), 0u);
  auto* expand=s.get_by_role(Role::Button,"Expand");
  REQUIRE(expand);
  f32 collapsed=panel->rect.h();
  EXPECT_EQ(collapsed,24.f*20);
  EXPECT(s.box(expand).y1<=s.box(panel).y0);
  s.click(expand); EXPECT(panel->rect.h()>collapsed);
  s.click(s.get_by_role(Role::Button,"Collapse"));
  EXPECT_EQ(panel->rect.h(),collapsed);
  s.wheel(panel, {0, -3});
  EXPECT(panel->scroll().y > 0);
  s.focus(panel);
  s.key(platform::Key::End);
  EXPECT(s.query_by_text("49"));
  s.key(platform::Key::Home);
  EXPECT(s.query_by_text(" 1"));
}
TEST(code_runs_glyph_colors_follow_theme) {
  Screen s({.pixels = true});
  s.rt.theme.set_mode(ThemeMode::Light);
  s.mount(Ink);
  auto count = [&](bool dark) {
    u32 n = 0;
    for (const auto& q : s.rt.dl.quads)
      if (q.color == (dark ? rgb(0xd5ff92) : rgb(0x981919))) n++;
    return n;
  };
  EXPECT(count(false) >= 3);
  s.rt.theme.set_mode(ThemeMode::Dark);
  s.act();
  EXPECT(count(true) >= 3);
}
TEST(code_ink_contrast_and_emphasis) {
  auto luminance=[](Color c) {
    auto channel=[](u8 v) { f64 s=v/255.;return s<=.04045 ? s/12.92 : pow((s+.055)/1.055,2.4); };
    return .2126*channel(c.r)+.7152*channel(c.g)+.0722*channel(c.b);
  };
  for (u32 dark=0;dark<2;dark++) {
    auto& palette=syntax::kCodeThemes[dark];
    auto bg=luminance(rgb(dark ? 0x09090b : 0xffffff));
    for(u32 t=0;t<(u32)syntax::Tok::Count;t++) {
      auto ink=luminance(palette.color[t]);
      f64 ratio=(max(bg,ink)+.05)/(min(bg,ink)+.05);
      f64 need=4.5;
      if (t==(u32)syntax::Tok::Comment) need=dark ? 4.0 : 4.5;
      else if (t==(u32)syntax::Tok::Variable && !dark) need=3.4;
      EXPECT(ratio>=need);
    }
    EXPECT(!(palette.font[(u32)syntax::Tok::Comment]&syntax::FontItalic));
  }
}
// Syntax bold draws in a bold mono face at the regular advance, so the columns after a bold token
// stay on the grid; struck and link tokens draw their lines in the token's color.
TEST(code_block_bold_tokens_keep_columns) {
  Screen s({.pixels = true});
  s.rt.theme.set_mode(ThemeMode::Light);
  static constexpr Str source = "**bold** ~~gone~~ [link](u)";
  static constexpr CodeFile notes[] = {{"notes.md", syntax::Lang::Markdown, source, {}}};
  s.mount(CodeBlock, {.files = {notes, 1}});
  Element* code = s.get_by_text(source);
  REQUIRE(code);
  if (code->tag != Tag::Text) code = code->first;
  REQUIRE(code && code->text_runs());
  TextRuns* runs = code->text_runs();
  auto at = [&](u32 i) -> const text::ColorRun* {
    for (u32 k = 0; k < runs->len; k++)
      if (runs->data()[k].from <= i && i < runs->data()[k].to) return &runs->data()[k];
    return nullptr;
  };
  const text::ColorRun *bold = at(0), *gone = at(9), *link = at(19), *url = at(25);
  REQUIRE(bold && gone && link && url);
  EXPECT_EQ((u32)bold->weight, text::kRunBolder);
  EXPECT(gone->strike && !gone->underline && !gone->weight);
  EXPECT(link->underline && url->underline && !link->strike && !link->weight);
  const text::TextLayout* t = s.rt.text_of(code);
  REQUIRE(t && t->glyphs.len);
  u32 wrong = 0;
  for (u32 g = 0; g < t->glyphs.len; g++) {
    text::FaceRef f = t->faces[t->glyphs[g].face];
    bool heavy = f.font && (f.font->weight >= 600 || (f.synth & text::SynthBold));
    wrong += heavy != (t->chars[t->glyphs[g].ch].src < 8);
  }
  EXPECTF(!wrong, "%u glyphs in the wrong weight (bold is bytes 0..8)", wrong);
  auto caret = [&](u32 i) { return text::text_caret_rect(t, {i, false}).x0; };
  f32 advance = caret(10) - caret(9);  // a regular glyph
  REQUIRE(advance > 1);
  for (u32 i = 0; i <= (u32)source.len(); i++)
    EXPECTF(fabsf(caret(i) - caret(0) - (f32)i * advance) < 0.05f, "column %u at %.3f px, the grid %.3f px", i,
            (f64)(caret(i) - caret(0)), (f64)(i * advance));
  const syntax::Theme& light = syntax::kCodeThemes[0];
  f32 struck = 0, linked = 0, urled = 0;
  u32 strike_n = 0, link_n = 0;
  for (const auto& q : s.rt.dl.quads) {
    if (q.kind != gpu::QuadRect) continue;
    f32 w = q.x1 - q.x0;
    if (q.color == light.color[(u32)syntax::Tok::Strike]) {
      strike_n++;
      struck = w;
    } else if (q.color == light.color[(u32)syntax::Tok::Link]) {
      link_n++;
      if (w > 2 * advance) linked = w;
      else urled = w;
    }
  }
  EXPECT_EQ(strike_n, 1u);
  EXPECT_EQ(link_n, 2u);
  EXPECT_NEAR(struck, 8 * advance, 1);  // "~~gone~~"
  EXPECT_NEAR(linked, 4 * advance, 1);  // "link"
  EXPECT_NEAR(urled, advance, 1);       // "u"
  if (test::verbose())
    printf("  bold mono %s, advance %.3f px; strike %.1f px, link %.1f px, url %.1f px wide\n",
           t->faces[t->glyphs[0].face].synth & text::SynthBold ? "synthetic" : "file", (f64)advance, (f64)struck,
           (f64)linked, (f64)urled);
}
TEST(code_block_compact_alignment_at_three_scales) {
  constexpr f32 scales[]={1,1.5f,2};
  for (f32 scale:scales) {
    f32 x[3]={};
    bool have_lines=true;
    for(u32 gutter=0;gutter<2;gutter++) {
      Screen s({.viewport={480,240},.scale=scale});
      s.mount(CodeBlock,{{files,2},"Example",gutter!=0});
      auto* panel=s.get_by_role(Role::TabPanel);
      REQUIRE(panel && panel->first && panel->first->first);
      auto* copy=s.get_by_role(Role::Button,"Copy code");
      REQUIRE(copy && copy->parent && copy->parent->first);
      auto* header=copy->parent;
      auto* ink=panel->first->first->first;
      REQUIRE(ink);
      x[0]=scale*s.box(header->first).x0;
      auto* shaped=s.rt.text_of(ink);
      if (shaped && shaped->lines.len) x[1+gutter]=scale*(s.box(ink).x0+shaped->lines[0].x);
      else {
        EXPECTF(false,"no public line geometry at scale %.1f, gutter %u",(double)scale,gutter);
        have_lines=false;
      }
      EXPECT_EQ(s.box(header).h(),32.f);
      EXPECT_EQ(s.box(panel->first->first).h(),20.f);
      EXPECT_EQ(s.box(header).y1,s.box(panel->first->first).y0);
      EXPECT_EQ(s.box(panel->first->last).y1,s.box(panel).y1);
    }
    if (!have_lines) continue;
    EXPECT(abs(x[0]-x[1])<=1 && abs(x[0]-x[2])<=1);
    if(test::verbose())printf("  %.0f%% device x: header %.2f, first code %.2f, first digit %.2f\n",
                              100.*scale,(f64)x[0],(f64)x[1],(f64)x[2]);
  }
}

TEST(code_block_scroll_guards_negative_nan_and_huge_offsets) {
  String source;
  for (u32 n = 1; n <= 60; ++n) {
    if (n > 1) source.append('\n');
    source.appendf("int line_%u = %u;", n, n);
  }
  CodeFile pages[] = {{"scroll.cpp", syntax::Lang::Cpp, source.str(), {}}, files[1]};
  Screen s({.viewport = {320, 420}});
  s.mount(CodeBlock, {{pages, 2}, {}, true});
  auto* panel = s.get_by_role(Role::TabPanel);
  REQUIRE(panel);

  auto dispatch_scroll = [&](f32 sy) {
    panel->set_scroll({0.f, sy});
    Event e;
    e.type = EventType::Scroll;
    e.target = panel;
    dispatch(&s.doc, e);
    s.act();
  };

  scroll_to(panel, {0.f, 480.f});
  s.act();
  EXPECT(!s.query_by_text("int line_1 = 1;", testing::Match::Substring));

  dispatch_scroll(-40.f);
  EXPECT(s.query_by_text("int line_1 = 1;", testing::Match::Substring));

  scroll_to(panel, {0.f, 480.f});
  s.act();
  dispatch_scroll(__builtin_nanf(""));
  EXPECT(s.query_by_text("int line_1 = 1;", testing::Match::Substring));

  scroll_to(panel, {0.f, 480.f});
  s.act();
  scroll_to(panel, {0.f, __builtin_nanf("")});
  s.act();
  EXPECT(s.query_by_text("int line_1 = 1;", testing::Match::Substring));

  scroll_to(panel, {0.f, 480.f});
  s.act();
  dispatch_scroll(__builtin_inff());
  EXPECT(s.query_by_text("int line_1 = 1;", testing::Match::Substring));

  dispatch_scroll(1e20f);
  EXPECT(s.query_by_text("int line_60 = 60;", testing::Match::Substring));

  scroll_to(panel, {0.f, 0.f});
  s.act();
  EXPECT(s.query_by_text("int line_1 = 1;", testing::Match::Substring));
  EXPECT_EQ(s.errors, 0u);
}

TEST(code_block_readonly_header_gutter_and_frame) {
  auto slot = [](const Element* el, Str name) -> Str {
    const Attr* a = el ? find_attr(el, name) : nullptr;
    return a ? a->value : Str();
  };
  static constexpr CodeFile single[] = {{"snippet.ts", syntax::Lang::TypeScript, "const x = 1;\nconst y = 2;", {}}};
  Screen s({.viewport = {420, 200}, .pixels = true});
  s.rt.theme.set_mode(ThemeMode::Light);
  s.mount(CodeBlock, {.files = {single, 1}, .numbers = true});

  Element* root = s.doc.root->first;
  REQUIRE(root && root->first);
  EXPECT_EQ(slot(root, "data-slot"), "code-block");
  EXPECT_EQ(root->style->radius[0], 0.f);
  EXPECT(root->style->background == rgb(0xFFFFFF));

  Element* header = root->first;
  EXPECT_EQ(slot(header, "data-slot"), "code-block-header");
  EXPECT(header->style->background == rgb(0xFFFFFF));
  Element* lang = s.get_by_text("typescript");
  REQUIRE(lang);
  EXPECT_EQ(slot(lang, "data-slot"), "code-block-lang");

  Element* copy = s.get_by_role(Role::Button, "Copy code");
  REQUIRE(copy);
  EXPECT_NEAR(s.box(copy).w(), 20.f, 0.1f);
  EXPECT_NEAR(s.box(copy).h(), 20.f, 0.1f);
  EXPECT_EQ(copy->style->radius[0], 4.f);

  Element* line = s.get_by_text("const x = 1;");
  REQUIRE(line && line->parent && line->parent->first);
  Element* gutter = line->parent->first;
  EXPECT_EQ(gutter->style->user_select, UserSelect::None);
  EXPECT_EQ(gutter->style->layout.border[SideRight], 1.f);
}

// syntax::code_runs gives the runs the block draws, field by field, for both surfaces.
TEST(code_runs_match_the_code_block) {
  static constexpr CodeFile sample[] = {{"one.cpp", syntax::Lang::Cpp, "int x = 1; // one", {}}};
  constexpr u32 ranges[][2] = {{0, 3}, {6, 7}, {8, 9}, {9, 10}, {11, 17}};
  for (u32 light = 0; light < 2; light++) {
    Screen s;
    s.mount(CodeBlock, {.files = {sample, 1}, .light_surface = light == 1});
    Element* code = s.get_by_text(sample[0].source);
    REQUIRE(code);
    if (code->tag != Tag::Text) code = code->first;
    REQUIRE(code && code->text_runs());
    Array<syntax::Span> spans;
    syntax::highlight_line(syntax::Lang::Cpp, {}, sample[0].source, 0, &spans);
    Array<text::ColorRun> runs;
    syntax::code_runs(sample[0].source, spans.slice(), 0, light == 1, &runs);
    const text::ColorRun* shown = code->text_runs()->data();
    REQUIRE_EQ(code->text_runs()->len, 5u);
    REQUIRE_EQ(runs.len, 5u);
    for (u32 i = 0; i < 5; i++) {
      const text::ColorRun& a = runs[i];
      const text::ColorRun& b = shown[i];
      EXPECT_EQ(a.from, ranges[i][0]);
      EXPECT_EQ(a.to, ranges[i][1]);
      EXPECT(a.from == b.from && a.to == b.to && a.light == b.light && a.dark == b.dark);
      EXPECT(a.oblique == b.oblique && a.underline == b.underline && a.strike == b.strike && a.italic == b.italic);
      EXPECT(a.position == b.position && a.family == b.family && a.weight == b.weight && a.reserved == b.reserved);
    }
    EXPECT(!runs[4].oblique);
    EXPECT(runs[1].light == syntax::kCodeThemes[0].color[(u32)syntax::Tok::Punctuation]);
    EXPECT(runs[1].dark == syntax::kCodeThemes[light ? 0 : 1].color[(u32)syntax::Tok::Punctuation]);
    // A base shifts every run, as for a line inside a larger text.
    runs.clear();
    syntax::code_runs(sample[0].source, spans.slice(), 100, light == 1, &runs);
    REQUIRE_EQ(runs.len, 5u);
    EXPECT(runs[0].from == 100 && runs[4].to == 117);
  }
  // The token's font bits reach both alike: in Markdown, "**bold**" (0 to 8) draws a step bolder,
  // "~~gone~~" (9 to 17) struck and "[link](u)" (18 to 27) underlined.
  static constexpr CodeFile notes[] = {{"notes.md", syntax::Lang::Markdown, "**bold** ~~gone~~ [link](u)", {}}};
  Screen s;
  s.mount(CodeBlock, {.files = {notes, 1}});
  Element* code = s.get_by_text(notes[0].source);
  REQUIRE(code);
  if (code->tag != Tag::Text) code = code->first;
  REQUIRE(code && code->text_runs());
  Array<syntax::Span> spans;
  syntax::highlight_line(syntax::Lang::Markdown, {}, notes[0].source, 0, &spans);
  Array<text::ColorRun> runs;
  syntax::code_runs(notes[0].source, spans.slice(), 0, false, &runs);
  const text::ColorRun* shown = code->text_runs()->data();
  REQUIRE_EQ(runs.len, code->text_runs()->len);
  const text::ColorRun *bold = nullptr, *gone = nullptr, *link = nullptr;
  for (u32 i = 0; i < runs.len; i++) {
    const text::ColorRun& a = runs[i];
    const text::ColorRun& b = shown[i];
    EXPECT(a.from == b.from && a.to == b.to && a.light == b.light && a.dark == b.dark);
    EXPECT(a.oblique == b.oblique && a.underline == b.underline && a.strike == b.strike && a.italic == b.italic);
    EXPECT(a.position == b.position && a.family == b.family && a.weight == b.weight && a.reserved == b.reserved);
    if (a.from == 0) bold = &a;
    if (a.from <= 9 && 9 < a.to) gone = &a;
    if (a.from <= 19 && 19 < a.to) link = &a;
  }
  REQUIRE(bold && gone && link);
  EXPECT_EQ((u32)bold->weight, text::kRunBolder);
  EXPECT(gone->strike && !gone->weight);
  EXPECT(link->underline && !link->strike);
}

}  // namespace iw::ui::test_code_block
