#include "test.h"
#include "../apps/gallery/gallery_app.h"
#include "ui/testing.h"

namespace gallery::test_typography {

TEST(gallery_typography_renders_semantic_content_and_copies_each_recipe) {
  using testing::Role;
  Router router(routes::kTable, {.initial = "/typography"});
  testing::Screen screen({.viewport = {1280, 820}});
  screen.mount(Gallery, GalleryProps{.router = &router, .stats = false});
  REQUIRE(screen.query_by_role(Role::Heading, "Field notes"));
  auto* table = screen.query_by_role(Role::Table, "Track measurements");
  REQUIRE(table);
  EXPECT(screen.within(table).query_all_by_role(Role::ColumnHeader).len == 2);
  EXPECT(screen.within(table).query_all_by_role(Role::Cell).len == 4);
  EXPECT(screen.query_all_by_role(Role::ListItem).len == 2);

  auto buttons = screen.query_all_by_role(Role::Button, "Copy code");
  REQUIRE(buttons.len == 3);
  const Str samples[] = {"el(Tag::Blockquote,", "el(Tag::Table,", "text::RunPosition::Sub"};
  for (u32 i = 0; i < buttons.len; ++i) {
    if (scroll_into_view(buttons[i])) screen.act();
    screen.click(buttons[i]);
    for (u32 j = 0; j < buttons.len; ++j)
      EXPECTF((find(screen.clipboard.str(), samples[j]) >= 0) == (i == j), "recipe %u copied, sample %u", i, j);
  }
}

// The glyphs of one word of a laid-out text, by the faces they use.
struct WordFaces {
  u32 glyphs = 0, heavy = 0, sub = 0, super = 0, other_font = 0;
  f32 narrowest = 1e30f, widest = 0;
};
static WordFaces word_faces(const text::TextLayout* t, Str word) {
  WordFaces w;
  i64 at = find(t->text.str(), word);
  if (at < 0) return w;
  for (const auto& g : t->glyphs) {
    u32 src = t->chars[g.ch].src;
    if (src < (u32)at || src >= (u32)at + (u32)word.len()) continue;
    const text::FaceRef& f = t->faces[g.face];
    w.glyphs++;
    w.heavy += f.font && (f.font->weight >= 600 || (f.synth & text::SynthBold));
    w.sub += f.position == (u8)text::RunPosition::Sub;
    w.super += f.position == (u8)text::RunPosition::Super;
    w.other_font += f.font != t->faces[0].font;
    w.narrowest = min(w.narrowest, g.advance);
    w.widest = max(w.widest, g.advance);
  }
  return w;
}
// The caret distance across a word of a one-line stretch of text.
static f32 word_width(const text::TextLayout* t, Str word) {
  i64 at = find(t->text.str(), word);
  if (at < 0) return 0;
  return text::text_caret_rect(t, {(u32)at + (u32)word.len(), false}).x0 - text::text_caret_rect(t, {(u32)at, false}).x0;
}
// Rects of one color in the last frame; width is the last one's.
static u32 rects_of(testing::Screen& screen, Color c, f32* width) {
  u32 n = 0;
  for (const auto& q : screen.rt.dl.quads)
    if (q.kind == gpu::QuadRect && q.color == c) {
      n++;
      *width = q.x1 - q.x0;
    }
  return n;
}

// The styled runs recipe is one paragraph, one Text: its runs pick a bold face, the theme's code
// font and the sub and superscript sizes, and draw their lines in the run's color in each mode.
TEST(gallery_typography_styled_runs_share_one_text) {
  Router router(routes::kTable, {.initial = "/typography"});
  testing::Screen screen({.viewport = {1280, 820}});
  screen.rt.theme.set_mode(ThemeMode::Light);
  screen.mount(Gallery, GalleryProps{.router = &router, .stats = false});
  constexpr Str note = "Mix the plaster before H2O pools in the print, then label the cast with track_id. A round "
                       "print's area grows with r2. Casts are due Friday Monday; the guide calls a trail שביל.";
  auto paragraph = [&]() -> Element* {
    Element* el = screen.query_by_text(note);
    return el && el->tag != Tag::Text ? el->first : el;
  };
  Element* el = paragraph();
  REQUIRE(el && el->tag == Tag::Text && el->text_runs());
  EXPECT_EQ(el->text_runs()->len, 7u);
  text::ColorRun struck{}, linked{};
  for (u32 k = 0; k < el->text_runs()->len; k++) {
    const text::ColorRun& r = el->text_runs()->data()[k];
    if (r.strike) struck = r;
    if (r.underline) linked = r;
  }
  EXPECT(struck.strike && struck.from == (u32)find(note, "Friday") && struck.light.a && struck.dark.a);
  EXPECT(linked.underline && linked.from == (u32)find(note, "guide") && linked.light.a && linked.dark.a);
  if (scroll_into_view(el)) screen.act();
  const text::TextLayout* t = screen.rt.text_of(el);
  REQUIRE(t && t->glyphs.len);
  WordFaces mix = word_faces(t, "Mix"), before = word_faces(t, "before"), water = word_faces(t, "H2O"),
            code = word_faces(t, "track_id"), squared = word_faces(t, "r2"), trail = word_faces(t, "שביל");
  EXPECT(mix.glyphs == 3 && !mix.heavy && !mix.other_font);
  EXPECT(before.glyphs && before.heavy == before.glyphs);
  EXPECT(water.glyphs == 3 && water.sub == 1 && !water.super);
  EXPECT(squared.glyphs == 2 && squared.super == 1 && !squared.sub);
  EXPECTF(code.glyphs == 8 && code.other_font == 8 && code.widest - code.narrowest < 0.01f,
          "track_id: %u glyphs, %u in another face, advances %.3f..%.3f px", code.glyphs, code.other_font,
          (f64)code.narrowest, (f64)code.widest);
  EXPECT(trail.glyphs && trail.heavy == trail.glyphs);
  for (u32 dark = 0; dark < 2; dark++) {
    screen.rt.theme.set_mode(dark ? ThemeMode::Dark : ThemeMode::Light);
    screen.act();
    el = paragraph();
    REQUIRE(el && (t = screen.rt.text_of(el)));
    f32 strike = 0, underline = 0, stale = 0;
    EXPECT_EQ(rects_of(screen, dark ? struck.dark : struck.light, &strike), 1u);
    EXPECT_EQ(rects_of(screen, dark ? linked.dark : linked.light, &underline), 1u);
    EXPECT_EQ(rects_of(screen, dark ? linked.light : linked.dark, &stale), 0u);
    EXPECT_NEAR(strike, word_width(t, "Friday"), 1);
    EXPECT_NEAR(underline, word_width(t, "guide"), 1);
    if (test::verbose())
      printf("  %s: strike %.1f px (Friday %.1f), underline %.1f px (guide %.1f), %u lines\n", dark ? "dark" : "light",
             (f64)strike, (f64)word_width(t, "Friday"), (f64)underline, (f64)word_width(t, "guide"), t->lines.len);
  }
}

// The code palette chips draw the code block's font treatments: bold in a bold face, links
// underlined and struck tokens struck through, in the token's color.
static Element* palette_chip(Element* e, Str label) {
  const Attr* slot = find_attr(e, "data-slot");
  if (slot && slot->value == "palette-chip" && e->first && e->first->text == label) return e->first;
  for (Element* c = e->first; c; c = c->next)
    if (Element* hit = palette_chip(c, label)) return hit;
  return nullptr;
}
TEST(gallery_code_palette_chips_draw_font_treatments) {
  Router router(routes::kTable, {.initial = "/code-block"});
  testing::Screen screen({.viewport = {1280, 820}});
  screen.rt.theme.set_mode(ThemeMode::Light);
  screen.mount(Gallery, GalleryProps{.router = &router, .stats = false});
  Element *heading = palette_chip(screen.doc.root, "Heading"), *link = palette_chip(screen.doc.root, "Link"),
          *strike = palette_chip(screen.doc.root, "Strike"), *keyword = palette_chip(screen.doc.root, "Keyword");
  REQUIRE(heading && link && strike && keyword);
  if (scroll_into_view(heading)) screen.act();
  WordFaces bold = word_faces(screen.rt.text_of(heading), "Heading"),
            plain = word_faces(screen.rt.text_of(keyword), "Keyword");
  EXPECT(bold.glyphs == 7 && bold.heavy == 7);
  EXPECT(plain.glyphs == 7 && !plain.heavy);
  const syntax::Theme& light = syntax::kCodeThemes[0];
  f32 underline = 0, struck = 0;
  EXPECT_EQ(rects_of(screen, light.color[(u32)syntax::Tok::Link], &underline), 1u);
  EXPECT_EQ(rects_of(screen, light.color[(u32)syntax::Tok::Strike], &struck), 1u);
  EXPECT_NEAR(underline, word_width(screen.rt.text_of(link), "Link"), 1);
  EXPECT_NEAR(struck, word_width(screen.rt.text_of(strike), "Strike"), 1);
}

}  // namespace gallery::test_typography
