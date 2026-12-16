// bench_editor_marks: the editor view (editor/editor_view.h) on 200 paragraphs, each
// "a **bold** b *italic* c `code` d [link](x)" and its number (paragraph 7 reads "a bold b italic c
// code d link 007", so no two rows share a shaping), in a 640x480 px textbox. Each case runs twice
// on the same text: with the runs the marks set (#396: bold one weight step bolder, code in the mono
// face, the link in its color and underlined) and, as _color, with runs like the ones before #396:
// bold, code and the link highlighted (the one highlight color for all three, where the old slots
// gave each its own; a color run each either way) and italic slanted at paint, so no run changes the
// font or draws a line. The cases: the view's mount (41 rows render and 40 stay: the 20 in view and
// 20 of overscan below them), a keystroke in the fourth paragraph (its row renders and shapes again)
// and a repaint of the textbox (the 20 rows in view emitted again); headless (the UI's CPU work
// only).
#include "harness.h"
#include "scenes.h"
#include "editor/editor_view.h"
#include "model/history.h"
#include "model/plugins/basics.h"
#include "model/plugins/links.h"
#include "text/font.h"
#include "text/fonts.h"
#include "text/text_layout.h"

using namespace iw;
using namespace iw::bench;

namespace {

// A paragraph's parts before its number: the text, its mark, and the mark of the _color twin (a
// highlight: a color alone, as each of these marks drew before #396).
struct MarkPart {
  Str text, mark, color_mark;
};
constexpr MarkPart kMarkParts[] = {{"a "},  {"bold", "strong", "highlight"}, {" b "}, {"italic", "em", "em"},
                                   {" c "}, {"code", "code", "highlight"},   {" d "}, {"link", "link", "highlight"}};
constexpr u32 kParagraphs = 200;
constexpr u32 kRowBytes = 33;   // "a bold b italic c code d link 007"
constexpr u32 kRowGlyphs = 25;  // its 8 spaces draw no glyph
// The rows the list keeps at the top: the 480 px textbox and its 2 x 240 px of overscan, all below
// it there, take 960 px, rows 0 to 39 of 24.5 px.
constexpr u32 kMounted = 40;
// The rows a mount renders: its first pass sizes the window before the textbox has a height, from
// the 800 px window and the list's 32 px row estimate (1280 px, rows 0 to 40), and the second pass
// drops row 40.
constexpr u32 kRendered = 41;
constexpr u32 kInView = 20;   // in the 480 px textbox: rows 0 to 19, row 19 in part
constexpr u32 kTypedRow = 3;  // the fourth paragraph
constexpr u32 kTypedAt = 8;   // after "a bold b"
// The caret: each paragraph takes its text and the two tokens that open and close it.
constexpr i32 kCaret = (i32)(kTypedRow * (kRowBytes + 2) + 1 + kTypedAt);
static_assert(kCaret == 114);

// Paragraph i's text, with the x typed after "a bold b" when typed.
void row_text(String* out, u32 i, bool typed) {
  out->clear();
  out->appendf("a bold b%s italic c code d link %03u", typed ? "x" : "", i);
}

model::MarkRef mark_of(const model::Schema* schema, Str name) {
  const model::MarkType* type = schema->mark_type(name);
  return name == "link" ? type->create(model::attrs(type, "href", "x").get()) : type->create();
}

// The document: 200 paragraphs of the parts and their number, the caret after "a bold b" in the
// fourth. runs: the parts' marks, else the twin's.
model::StateRef marks_document(bool runs) {
  const model::PluginRef plugins[] = {model::blocks_plugin(),
                                      model::history_plugin(),
                                      model::marks_plugin(),
                                      model::mention_plugin(),
                                      model::markdown_shortcuts_plugin(),
                                      model::links_plugin()};
  const Slice<const model::PluginRef> list = {plugins, IW_COUNT(plugins)};
  const model::StateRef base = model::state_create({.plugins = list});
  const model::Schema* schema = base->schema();
  const model::NodeType* paragraph = schema->node_type("paragraph");
  Array<model::NodeRef> blocks, texts;
  Array<const model::Node*> nodes;
  String number;
  for (u32 i = 0; i < kParagraphs; ++i) {
    texts.clear();
    for (const MarkPart& p : kMarkParts) {
      const Str name = runs ? p.mark : p.color_mark;
      if (!name.len()) {
        texts.push(model::text_node(schema, p.text));
        continue;
      }
      const model::MarkRef mark = mark_of(schema, name);
      const model::Mark* marks[] = {mark.get()};
      texts.push(model::text_node(schema, p.text, model::mark_set_from({marks, 1}).get()));
    }
    number.clear();
    number.appendf(" %03u", i);
    texts.push(model::text_node(schema, number.str()));
    nodes.clear();
    for (const model::NodeRef& t : texts) nodes.push(t.get());
    blocks.push(paragraph->create_checked(nullptr, model::Fragment::from_array(nodes.slice())));
  }
  nodes.clear();
  for (const model::NodeRef& p : blocks) nodes.push(p.get());
  const model::NodeRef doc = schema->top_node_type->create_checked(nullptr, model::Fragment::from_array(nodes.slice()));
  IW_CHECK(doc && doc->content_size() == (i32)(kParagraphs * (kRowBytes + 2)));
  const model::Selection caret = model::text_selection(doc.get(), kCaret);
  return model::state_create({.schema = schema, .doc = doc.get(), .selection = &caret, .plugins = list});
}

model::StateRef g_state;  // the document of the scene being made
editor::EditorHandle g_editor;
StateHandle<bool> g_shown;

model::StateRef page_state() { return g_state; }

Node* Page() {
  g_editor = editor::use_editor(page_state);
  StateHandle<bool> shown = use_state(true);
  g_shown = shown;
  return div("flex h-screen flex-col p-4",
                shown.get() ? editor::editor_view(g_editor, {.classes = "h-[480px] w-[640px]"}) : nullptr);
}

struct EditorScene {
  Runtime rt;
  Element* box = nullptr;  // the textbox
  Array<Element*> rows;    // the texts of the mounted rows, top to bottom
  u64 clock = kSceneClock;
  EditorScene() : rt(Scene::options()) {
    rt.resize({1280, 800}, 1);
    rt.mount(Page);
    rt.theme.set_root_classes(kSceneLight);  // the view reads the theme, which manages the root's classes
    settle();
    find_rows();
  }
  void frame() { rt.frame(nullptr); }
  // Frames until nothing is pending; how many.
  u32 settle() {
    u32 n = 0;
    for (; n < 16 && rt.pending(); n++) frame();
    return n;
  }
  Element* find(Element* el, Str name, Str value) {
    if (const Attr* a = find_attr(el, name); a && a->value == value) return el;
    for (Element* c = el->first; c; c = c->next)
      if (Element* f = find(c, name, value)) return f;
    return nullptr;
  }
  void collect(Element* el) {
    for (Element* c = el->first; c; c = c->next) {
      if (c->tag == Tag::Text) rows.push(c);
      else collect(c);
    }
  }
  void find_rows() {
    rows.clear();
    box = rt.doc.root ? find(rt.doc.root, "role", "textbox") : nullptr;
    if (box) collect(box);
  }
  // Input a second apart: each edit is an undo step of its own (the history keeps the last 100).
  void send(platform::Event e) {
    clock += 1'000'000'000;
    e.time = clock;
    rt.input(e);
  }
  // A key press and its text (cp), then a frame.
  void key(platform::Key k, u32 cp = 0) {
    send({.kind = platform::EventKind::KeyDown, .key = k});
    if (cp) send({.kind = platform::EventKind::Text, .codepoint = cp});
    send({.kind = platform::EventKind::KeyUp, .key = k});
    frame();
  }
};

// A row's runs: bold one weight step bolder, italic slanted, code in the mono face and the link in
// the link color, underlined; with _color, bold, code and the link in the highlight's color and
// italic slanted. typed: past the x typed after "a bold b".
void expected_runs(bool runs, bool typed, text::ColorRun* out) {
  const editor::detail::EditorPalette& pal = editor::detail::editor_palette();
  const Color hl = pal.light[editor::detail::kEditorInkHighlight], hd = pal.dark[editor::detail::kEditorInkHighlight];
  const Color ll = pal.light[editor::detail::kEditorInkLink], ld = pal.dark[editor::detail::kEditorInkLink];
  const u32 s = typed ? 1 : 0;
  if (runs) {
    out[0] = {.from = 2, .to = 6, .weight = text::kRunBolder};
    out[2] = {.from = 18 + s, .to = 22 + s, .family = text::RunFamily::Mono};
    out[3] = {.from = 25 + s, .to = 29 + s, .light = ll, .dark = ld, .underline = 1};
  } else {
    out[0] = {.from = 2, .to = 6, .light = hl, .dark = hd};
    out[2] = {.from = 18 + s, .to = 22 + s, .light = hl, .dark = hd};
    out[3] = {.from = 25 + s, .to = 29 + s, .light = hl, .dark = hd};
  }
  out[1] = {.from = 9 + s, .to = 15 + s, .oblique = 1};
}

// A mounted row as the editor rendered paragraph i: its text, the 4 runs its marks set (font fields
// and lines only with runs), and its glyphs: bold in a bold face of its own and code in a face of
// its own with runs, every other glyph in the element's face.
void check_row(Bench& b, EditorScene* s, u32 i, bool runs, bool typed) {
  Element* el = s->rows[i];
  String want;
  row_text(&want, i, typed);
  text::ColorRun expected[4];
  expected_runs(runs, typed, expected);
  TextRuns* r = el->text_runs();
  b.require_work(el->text == want.str() && r && r->len == 4 && r->layout == runs && r->lines == runs && r->paint,
                 "a row should show its paragraph with 4 runs, font fields and lines only with runs");
  if (b.work_error) return;
  for (u32 k = 0; k < 4; ++k) {
    const text::ColorRun& got = r->data()[k];
    b.require_work(got.from == expected[k].from && got.to == expected[k].to &&
                       editor::detail::editor_same_style(got, expected[k]),
                   "a row's runs should be the fields its marks set");
  }
  TextLayout* t = s->rt.text_of(el);
  u32 bold = 0, mono = 0;
  for (const text::Glyph& g : t->glyphs) {
    if (g.flags & text::GlyphInvisible) continue;
    const u32 src = t->chars[g.ch].src;
    const bool in_bold = runs && src >= expected[0].from && src < expected[0].to;
    const bool in_code = runs && src >= expected[2].from && src < expected[2].to;
    const text::FaceRef f = t->faces[g.face];
    const bool heavy = f.font && (f.font->weight >= 600 || (f.synth & text::SynthBold));
    bold += in_bold;
    mono += in_code;
    b.require_work(in_bold   ? g.face != 0 && heavy
                   : in_code ? g.face != 0 && f.font != t->faces[0].font
                             : g.face == 0,
                   "bold and code glyphs should use faces of their own, the others the element's");
  }
  b.require_work(bold == (runs ? 4u : 0u) && mono == (runs ? 4u : 0u),
                 "with runs, the 4 letters of bold and of code should draw in their faces");
}

void check_rows(Bench& b, EditorScene* s, bool runs) {
  b.require_work(s->box && s->rows.len == kMounted, "the view should mount 40 rows");
  for (u32 i = 0; i < s->rows.len && !b.work_error; ++i) check_row(b, s, i, runs, false);
}

void end_case(Bench& b, EditorScene* s) {
  b.require_work(editor::editor_misuse_count() == 0, "the editor should report no misuse");
  heap_delete(s);
  g_state = {};
}

// The view mounts again (the page shows it after hiding it), in one frame of 2 passes: its 41 rows
// render and mount, each shaping its text once, with a font span per bold and code stretch (82; none
// with _color), and the second pass drops row 40 (kRendered).
void mount_case(Bench& b, bool runs) {
  g_state = marks_document(runs);
  EditorScene* s = heap_new<EditorScene>();
  check_rows(b, s, runs);
  text::TextWork before;
  editor::EditorStats was;
  u32 frames = 0;
  if (!b.work_error)
    b.run(steps(
        [&] {
          g_shown.set(false);
          s->settle();
          before = text::text_work();
          was = g_editor.stats();
        },
        [&] {
          g_shown.set(true);
          frames = s->settle();
        },
        [&] {
          const text::TextWork after = text::text_work();
          const editor::EditorStats now = g_editor.stats();
          s->find_rows();
          b.require_work(frames == 1 && s->rt.stats.passes == 2 && s->rows.len == kMounted &&
                             now.rows_mounted - was.rows_mounted == kRendered && after.shapes - before.shapes == kRendered &&
                             after.font_spans - before.font_spans == (runs ? 2 * kRendered : 0),
                         "the mount should shape its 41 rows once each in one frame of 2 passes, a font span per bold "
                         "and code stretch, and keep 40");
          b.count("frames", frames);
          b.count("passes", s->rt.stats.passes);
          b.count("rows_mounted", (f64)(now.rows_mounted - was.rows_mounted));
          b.count("rows_rendered", (f64)(now.rows_rendered - was.rows_rendered));
          b.count("blocks_rendered", (f64)(now.blocks_rendered - was.blocks_rendered));
          b.count("view_allocs", (f64)(now.view_allocs - was.view_allocs));
          b.count("shapes", (f64)(after.shapes - before.shapes));
          b.count("font_spans", (f64)(after.font_spans - before.font_spans));
        }));
  b.metric("paragraphs", kParagraphs);
  b.metric("mounted_rows", s->rows.len);
  b.metric("elements", s->rt.ui.memory().elements);
  end_case(b, s);
}

// A keystroke in the fourth paragraph: x after "a bold b". Its row renders (one block) and shapes
// its text once, with a font span per bold and code stretch (2; none with _color), in one frame; no
// other row renders. Before timing, x and then Backspace each do that work.
void type_case(Bench& b, bool runs) {
  g_state = marks_document(runs);
  EditorScene* s = heap_new<EditorScene>();
  check_rows(b, s, runs);
  if (b.work_error) {
    end_case(b, s);
    return;
  }
  ui::focus(&s->rt.doc, s->box, false);
  s->settle();
  text::TextWork before;
  editor::EditorStats was;
  auto record = [&] {
    before = text::text_work();
    was = g_editor.stats();
  };
  auto check_key = [&](bool typed) {
    const text::TextWork after = text::text_work();
    const editor::EditorStats now = g_editor.stats();
    s->find_rows();
    b.require_work(s->rows.len == kMounted && now.rows_rendered - was.rows_rendered == 1 &&
                       now.blocks_rendered - was.blocks_rendered == 1 && now.rows_mounted == was.rows_mounted &&
                       after.shapes - before.shapes == 1 && after.font_spans - before.font_spans == (runs ? 2u : 0u) &&
                       !s->rt.pending(),
                   "a keystroke should render and shape one row in one frame, a font span per bold and code stretch");
    if (!b.work_error) check_row(b, s, kTypedRow, runs, typed);
  };
  for (u32 k = 0; k < 2 && !b.work_error; ++k) {
    record();
    if (k) s->key(platform::Key::Backspace);
    else s->key(platform::Key::X, 'x');
    check_key(k == 0);
  }
  bool typed = false;
  if (!b.work_error)
    b.run(steps(
        [&] {
          if (typed) s->key(platform::Key::Backspace);
          typed = false;
          record();
        },
        [&] {
          s->key(platform::Key::X, 'x');
          typed = true;
        },
        [&] {
          const text::TextWork after = text::text_work();
          const editor::EditorStats now = g_editor.stats();
          check_key(true);
          count_frame(b, s->rt.stats);
          b.count("rows_rendered", (f64)(now.rows_rendered - was.rows_rendered));
          b.count("blocks_rendered", (f64)(now.blocks_rendered - was.blocks_rendered));
          b.count("transactions", (f64)(now.transactions - was.transactions));
          b.count("model_allocs", (f64)(now.model_allocs - was.model_allocs));
          b.count("view_allocs", (f64)(now.view_allocs - was.view_allocs));
          b.count("shapes", (f64)(after.shapes - before.shapes));
          b.count("font_spans", (f64)(after.font_spans - before.font_spans));
        }));
  b.metric("paragraphs", kParagraphs);
  end_case(b, s);
}

// Paint alone after the textbox's paint changed: the 20 rows that show in it (row 19, at y 481.5 to
// 506, crosses its bottom edge at 496) are emitted again, with the 25 glyphs of each row (500) and,
// with runs, each link's underline (20 rects in the link color; none with _color).
void repaint_case(Bench& b, bool runs) {
  g_state = marks_document(runs);
  EditorScene* s = heap_new<EditorScene>();
  check_rows(b, s, runs);
  if (b.work_error) {
    end_case(b, s);
    return;
  }
  const Rect view = element_box(s->box, &s->rt.doc).padding;
  u32 in_view = 0;
  for (Element* el : s->rows) {
    const Rect r = element_box(el->parent, &s->rt.doc).border;
    in_view += r.y0 < view.y1 && r.y1 > view.y0;
  }
  b.require_work(in_view == kInView, "the textbox should show 20 rows");
  const Color link = editor::detail::editor_palette().light[editor::detail::kEditorInkLink];
  u32 glyphs = 0, lines = 0;
  auto count_quads = [&] {
    glyphs = lines = 0;
    for (const gpu::Quad& q : s->rt.dl.quads) {
      glyphs += q.kind == gpu::QuadGlyph;
      lines += q.kind == gpu::QuadRect && q.color == link;
    }
  };
  PaintStats st;
  auto paint_box = [&] {
    mark_dirty(s->box, DirtyPaint);
    st = paint(&s->rt.doc, &s->rt.dl, s->rt.paint_ctx);
  };
  const u32 expected = runs ? kInView : 0;
  auto check_quads = [&] {
    count_quads();
    b.require_work(glyphs == kRowGlyphs * kInView && lines == expected,
                   "the 20 rows in view should draw 25 glyphs each and a line per link (none with _color)");
  };
  paint_box();
  check_quads();
  if (!b.work_error)
    b.run(steps([&] {}, paint_box,
                [&] {
                  check_quads();
                  b.count("visited", st.visited);
                  b.count("updated", st.updated);
                  b.count("quads", st.quads);
                  b.count("damage_kpx", (f64)st.damage_px * 1e-3);
                  b.count("glyph_quads", glyphs);
                  b.count("line_rects", lines);
                }));
  b.metric("rows_in_view", in_view);
  end_case(b, s);
}

}  // namespace

BENCH(editor_marks_mount) { mount_case(b, true); }
BENCH(editor_marks_mount_color) { mount_case(b, false); }
BENCH(editor_marks_type) { type_case(b, true); }
BENCH(editor_marks_type_color) { type_case(b, false); }
BENCH(editor_marks_repaint) { repaint_case(b, true); }
BENCH(editor_marks_repaint_color) { repaint_case(b, false); }

// Implementation files last (unity build): the model and its formats, the virtual list, then the UI
// stack (it has codec/inflate.cpp).
#include "format/json.cpp"
#include "model/core.cpp"
#include "model/schema.cpp"
#include "model/fragment.cpp"
#include "model/node.cpp"
#include "model/step.cpp"
#include "model/transform.cpp"
#include "model/text.cpp"
#include "model/regex.cpp"
#include "model/selection.cpp"
#include "model/caret.cpp"
#include "model/state.cpp"
#include "model/commands.cpp"
#include "model/keymap.cpp"
#include "model/inputrules.cpp"
#include "model/history.cpp"
#include "model/serialize.cpp"
#include "model/perf.cpp"
#include "model/plugins/basics.cpp"
#include "model/plugins/code.cpp"
#include "model/plugins/links.cpp"
#include "model/plugins/lists.cpp"
#include "model/plugins/quote.cpp"
#include "model/plugins/suggest.cpp"
#include "model/plugins/tablemap.cpp"
#include "model/plugins/tables.cpp"
#include "model/plugins/tables_paste.cpp"
#include "model/plugins/toggle.cpp"
#include "format/format.cpp"
#include "format/dom.cpp"
#include "format/html.cpp"
#include "format/markdown_format.cpp"
#include "format/binary.cpp"
#include "codec/deflate.cpp"
#include "ui/virtual_list.cpp"
#include "unity_ui.inc"
