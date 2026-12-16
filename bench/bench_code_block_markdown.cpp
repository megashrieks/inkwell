// bench_code_block_markdown: a markdown changelog of 320 rows in the code block's scrolling body
// (code_detail::Body of ui/components/code_block.h: the panel and its rows, without the header bar):
// headings, bold words, links, struck words, a quote, lists and an indented command, highlighted by
// the markdown lexer. Each case runs on the same rows twice: with the runs the body makes (bold in
// the mono bold face, links underlined, struck words crossed out) and, as _italic, with the mapping
// before font runs (the same colors and the paint-only slant, no weight and no lines). The cases:
// the body's mount (32 rows: the 24 in view and 8 of overscan), a layout after the text of every
// mounted row changed (one letter's case, so every row shapes again) and a repaint of the panel (the
// 24 rows in view emitted again); headless (the UI's CPU work only).
#include "harness.h"
#include "scenes.h"
#include "text/font.h"
#include "text/fonts.h"
#include "text/text_layout.h"

using namespace iw;
using namespace iw::bench;

namespace {

// The rows repeat these kinds; {n} is the row's issue number and {v} its release. Each kind's bold
// stretches (a font span each) and lines (a link's text and its address draw one each, a struck
// stretch one) are what the lexer and the body's mapping make of it.
struct RowKind {
  Str format;
  u32 bold, lines;
};
constexpr RowKind kKinds[] = {
    {"## Build {n}: version 3.{v}", 1, 0},
    {"- **Breaking:** sync takes a `SyncOptions` value instead of flags (#{n})", 1, 0},
    {"- Fixed a crash when a volume is removed during sync, see [issue {n}](https://example.com/issues/{n})", 0, 2},
    {"- ~~Removed~~ the old flush call; use **flush(all)** from now on (#{n})", 1, 1},
    {"- Thumbnails load in the background while the list scrolls (#{n})", 0, 0},
    {"- Docs: the [migration guide](https://example.com/docs/migrate/{n}) covers every new option", 0, 2},
    {"### Performance in build {n}", 1, 0},
    {"- Directory listings are **twice as fast** on network drives (#{n})", 1, 0},
    {"- ~~Experimental~~ cache warming is now on by default (#{n})", 0, 1},
    {"> **Note:** *v1* indexes convert on first start, see [the FAQ](https://example.com/faq#v1) (#{n})", 1, 2},
    {"1. Back up the index folder before upgrading (#{n})", 0, 0},
    {"2. Run the [index converter](https://example.com/tools/convert?to=v2&id={n}) once", 0, 2},
    {"3. Restart the app: the converter logs **every step** it takes (#{n})", 1, 0},
    {"Thanks to everyone who tested **nightly** builds ~~last week~~ and filed **issue {n}**.", 2, 1},
    {"    sync --volume data --dry-run --log {n}", 0, 0},
    {"*Checksums* are verified for every file (#{n})", 0, 0},
};
constexpr u32 kKindCount = IW_COUNT(kKinds);
constexpr u32 kRows = 20 * kKindCount;  // 20 releases
constexpr u32 kFirst = 4000;            // the first row's issue number
constexpr u32 kMounted = 32;            // the body's window at the top: 24 rows and twice 4 of overscan
constexpr u32 kInView = 24;             // the 480 px panel of 20 px rows

// The bold stretches (or the lines) of the first rows.
constexpr u32 first_rows(u32 rows, bool lines) {
  u32 n = 0;
  for (u32 i = 0; i < rows; i++) n += lines ? kKinds[i % kKindCount].lines : kKinds[i % kKindCount].bold;
  return n;
}
static_assert(first_rows(kMounted, false) == 18 && first_rows(kInView, true) == 16);

void append_row(String* out, u32 i) {
  Str f = kKinds[i % kKindCount].format;
  for (usize k = 0; k < f.len(); k++) {
    if (f[k] == '{') {
      out->appendf("%u", f[k + 1] == 'n' ? kFirst + i : i / kKindCount);
      k += 2;
    } else {
      out->append(f[k]);
    }
  }
}

// The body's cache of the changelog, every row scanned (the body scans the rows it shows; the checks
// read all of them). Without runs, each run keeps its colors and slant and drops its weight and
// lines: the mapping before font runs.
code_detail::FileCache* changelog(bool runs) {
  String source;
  for (u32 i = 0; i < kRows; i++) {
    if (i) source.append('\n');
    append_row(&source, i);
  }
  auto* cache = heap_new<code_detail::FileCache>();
  cache->update({"CHANGELOG.md", syntax::Lang::Markdown, source.str(), {}}, false);
  for (u32 i = 0; i < kRows; i++) cache->visible(i);
  if (!runs)
    for (const code_detail::CodeLine& l : cache->lines)
      for (u32 k = l.run_start; k < l.run_start + l.run_count; k++) {
        text::ColorRun& r = cache->run_pool[k];
        r.weight = 0;
        r.underline = 0;
        r.strike = 0;
      }
  return cache;
}

code_detail::FileCache* g_cache = nullptr;
StateHandle<bool> g_shown;

Node* Page() {
  StateHandle<bool> shown = use_state(true);
  g_shown = shown;
  return div("flex h-screen flex-col p-4",
                shown.get() ? component(code_detail::Body, {g_cache, g_cache->version, {}, "changelog", {}, false, false}) : nullptr);
}

struct CodeScene {
  Runtime rt;
  Element* panel = nullptr;
  Array<Element*> rows;  // the texts of the mounted rows, top to bottom
  CodeScene() : rt(Scene::options()) {
    rt.resize({1280, 800}, 1);
    rt.mount(Page);
    iw::ui::detail::replace_root_element_classes(rt.ui, kSceneLight);
    settle();
    find_rows();
  }
  void frame() { rt.frame(nullptr); }
  void settle() {
    for (u32 i = 0; i < 16 && rt.pending(); i++) frame();
  }
  Element* find(Element* el, Str name, Str value) {
    if (const Attr* a = find_attr(el, name); a && a->value == value) return el;
    for (Element* c = el->first; c; c = c->next)
      if (Element* f = find(c, name, value)) return f;
    return nullptr;
  }
  // The panel's column: a row per line of the window (no line numbers: the text first), then a
  // spacer for the rows below it.
  void find_rows() {
    rows.clear();
    panel = find(rt.doc.root, "id", "changelog");
    for (Element* row = panel && panel->first ? panel->first->first : nullptr; row; row = row->next)
      if (row->first && row->first->tag == Tag::Text) rows.push(row->first);
  }
};

// Every row's runs as its kind says (no weight and no lines without runs), and the mounted rows as
// the body made them: each one's line and runs, the glyphs of its bold stretches in a bold face of
// their own and every other glyph in the element's face.
void check_rows(Bench& b, CodeScene* s, const code_detail::FileCache& cache, bool runs) {
  for (u32 i = 0; i < kRows; i++) {
    const code_detail::CodeLine& l = cache.lines[i];
    const RowKind& kind = kKinds[i % kKindCount];
    u32 bold = 0, lines = 0;
    for (u32 k = l.run_start; k < l.run_start + l.run_count; k++) {
      bold += cache.run_pool[k].weight != 0;
      lines += cache.run_pool[k].underline || cache.run_pool[k].strike;
    }
    b.require_work(l.has_runs && bold == (runs ? kind.bold : 0) && lines == (runs ? kind.lines : 0),
                   "a row's runs should bolden and line what its kind says");
  }
  b.require_work(s->panel && s->rows.len == kMounted, "the body should mount 32 rows");
  if (b.work_error) return;
  for (u32 i = 0; i < kMounted; i++) {
    Element* el = s->rows[i];
    const code_detail::CodeLine& l = cache.lines[i];
    const RowKind& kind = kKinds[i % kKindCount];
    TextRuns* r = el->text_runs();
    b.require_work(el->text == cache.line(i) && r && r->len == l.run_count && r->layout == (runs && kind.bold) &&
                       r->lines == (runs && kind.lines),
                   "a mounted row should show its line with its runs");
    if (b.work_error) return;
    TextLayout* t = s->rt.text_of(el);
    Slice<const text::ColorRun> spans(cache.run_pool.data + l.run_start, l.run_count);
    u32 bold_glyphs = 0;
    for (const text::Glyph& g : t->glyphs) {
      if (g.flags & text::GlyphInvisible) continue;
      u32 src = t->chars[g.ch].src;
      bool in_bold = false;
      for (const text::ColorRun& c : spans) in_bold |= c.weight && src >= c.from && src < c.to;
      text::FaceRef f = t->faces[g.face];
      bool heavy = f.font && (f.font->weight >= 600 || (f.synth & text::SynthBold));
      bold_glyphs += in_bold;
      b.require_work(in_bold ? g.face != 0 && heavy : g.face == 0,
                     "a bold stretch's glyphs should use a bold face of their own, the others the element's");
    }
    b.require_work((bold_glyphs > 0) == (runs && kind.bold), "a row with a bold stretch should draw bold glyphs");
  }
}

// The page shows the body again: its 32 rows render, style, shape (once each, no other text) and
// lay out, and the 24 in view paint. Each bold stretch shapes as a font span of its own: 18 in these
// rows, none without runs.
void mount_case(Bench& b, bool runs) {
  code_detail::FileCache* cache = changelog(runs);
  g_cache = cache;
  CodeScene* s = heap_new<CodeScene>();
  check_rows(b, s, *cache, runs);
  text::TextWork before;
  if (!b.work_error)
    b.run(steps(
        [&] {
          g_shown.set(false);
          s->frame();
          before = text::text_work();
        },
        [&] {
          g_shown.set(true);
          s->frame();
        },
        [&] {
          text::TextWork after = text::text_work();
          s->find_rows();
          b.require_work(s->rows.len == kMounted && after.shapes - before.shapes == kMounted &&
                             after.font_spans - before.font_spans == (runs ? first_rows(kMounted, false) : 0),
                         "the mount should shape its 32 rows once each, a font span per bold stretch");
          count_frame(b, s->rt.stats);
          b.count("font_spans", (f64)(after.font_spans - before.font_spans));
        }));
  b.metric("rows", kRows);
  b.metric("mounted_rows", s->rows.len);
  b.metric("elements", s->rt.ui.memory().elements);
  heap_delete(s);
  heap_delete(cache);
}

// Layout alone after the text of every mounted row changed: each row alternates between its line
// and a copy with its first letter's case swapped (the same length, runs and width), so all 32
// shape again (a changed text misses the label cache), then build their lines and move. Before
// timing, each row changes alone, twice: one shape each time, with a font span per bold stretch
// (none without runs).
void layout_case(Bench& b, bool runs) {
  code_detail::FileCache* cache = changelog(runs);
  g_cache = cache;
  CodeScene* s = heap_new<CodeScene>();
  check_rows(b, s, *cache, runs);
  if (b.work_error) {
    heap_delete(s);
    heap_delete(cache);
    return;
  }
  String copies;
  u32 at[kMounted + 1];
  for (u32 i = 0; i < kMounted; i++) {
    at[i] = (u32)copies.len();
    copies.append(s->rows[i]->text);
  }
  at[kMounted] = (u32)copies.len();
  Str texts[2][kMounted];
  for (u32 i = 0; i < kMounted; i++) {
    char* c = copies.buf.data + at[i];
    while (c < copies.buf.data + at[i + 1] && !((*c | 32) >= 'a' && (*c | 32) <= 'z')) c++;
    if (c < copies.buf.data + at[i + 1]) *c ^= 32;
    texts[0][i] = s->rows[i]->text;
    texts[1][i] = sub(copies.str(), at[i], at[i + 1] - at[i]);
    b.require_work(texts[1][i] != texts[0][i], "each row should have a letter to change");
  }
  auto set_text = [&](u32 i, u32 k) {
    s->rows[i]->text = texts[k][i];
    mark_dirty(s->rows[i], DirtyLayout | DirtyPaint);
  };
  auto relayout = [&](LayoutStats* st) {
    s->rt.layout_ctx.stats = st;
    layout(&s->rt.doc, s->rt.layout_ctx);
    s->rt.layout_ctx.stats = nullptr;
  };
  for (u32 i = 0; i < kMounted; i++)
    for (u32 k = 1; k <= 2; k++) {  // the copy, then the line again
      text::TextWork w = text::text_work();
      set_text(i, k & 1);
      relayout(nullptr);
      clear_dirty(s->rt.doc.root);
      b.require_work(text::text_work().shapes - w.shapes == 1 &&
                         text::text_work().font_spans - w.font_spans == (runs ? kKinds[i % kKindCount].bold : 0),
                     "a changed row should shape again, a font span per bold stretch (none without runs)");
    }
  u32 next = 0;
  text::TextWork before;
  LayoutStats st;
  if (!b.work_error)
    b.run(steps(
        [&] {
          next ^= 1;
          for (u32 i = 0; i < kMounted; i++) set_text(i, next);
          before = text::text_work();
          st = {};
        },
        [&] { relayout(&st); },
        [&] {
          clear_dirty(s->rt.doc.root);
          text::TextWork after = text::text_work();
          b.require_work(after.shapes - before.shapes == kMounted &&
                             after.font_spans - before.font_spans == (runs ? first_rows(kMounted, false) : 0),
                         "every changed row should shape again, a font span per bold stretch");
          b.count("visits", (f64)st.visits);
          b.count("runs", (f64)st.runs);
          b.count("text_measures", (f64)st.text_measures);
          b.count("shapes", (f64)(after.shapes - before.shapes));
          b.count("font_spans", (f64)(after.font_spans - before.font_spans));
        }));
  for (u32 i = 0; i < kMounted; i++) set_text(i, 0);
  relayout(nullptr);
  clear_dirty(s->rt.doc.root);
  b.metric("rows", kRows);
  b.metric("changed_rows", kMounted);
  heap_delete(s);
  heap_delete(cache);
}

// Paint alone after the panel's paint changed: the 24 rows in view are emitted again, their glyphs
// and lines. With runs, their 16 lines are rects in the run colors (each link's text and address
// underlined, each struck stretch crossed out); none without runs.
void repaint_case(Bench& b, bool runs) {
  code_detail::FileCache* cache = changelog(runs);
  g_cache = cache;
  CodeScene* s = heap_new<CodeScene>();
  check_rows(b, s, *cache, runs);
  if (b.work_error) {
    heap_delete(s);
    heap_delete(cache);
    return;
  }
  Rect view = element_box(s->panel, &s->rt.doc).padding;
  u32 in_view = 0;
  for (Element* el : s->rows) {
    Rect r = element_box(el->parent, &s->rt.doc).border;
    in_view += r.y0 < view.y1 && r.y1 > view.y0;
  }
  b.require_work(in_view == kInView, "the panel should show 24 rows");
  const syntax::Theme& ink = syntax::kCodeThemes[0];
  const Color line_colors[] = {ink.color[(u32)syntax::Tok::Strike], ink.color[(u32)syntax::Tok::Link],
                               ink.color[(u32)syntax::Tok::Url]};
  auto lines_in_view = [&] {
    u32 n = 0;
    for (const gpu::Quad& q : s->rt.dl.quads) {
      if (q.kind != gpu::QuadRect || q.y0 >= view.y1 || q.y1 <= view.y0) continue;
      for (Color c : line_colors)
        if (q.color == c) {
          n++;
          break;
        }
    }
    return n;
  };
  u32 expected = runs ? first_rows(kInView, true) : 0;
  PaintStats st;
  auto paint_panel = [&] {
    mark_dirty(s->panel, DirtyPaint);
    st = paint(&s->rt.doc, &s->rt.dl, s->rt.paint_ctx);
  };
  paint_panel();
  b.require_work(lines_in_view() == expected, "the rows in view should draw a rect per line run (none without runs)");
  if (!b.work_error)
    b.run(steps([&] {}, paint_panel,
                [&] {
                  u32 lines = lines_in_view();
                  b.require_work(lines == expected, "the repaint should draw a rect per line run (none without runs)");
                  b.count("visited", st.visited);
                  b.count("updated", st.updated);
                  b.count("quads", st.quads);
                  b.count("damage_kpx", (f64)st.damage_px * 1e-3);
                  b.count("line_rects", lines);
                }));
  b.metric("rows_in_view", in_view);
  heap_delete(s);
  heap_delete(cache);
}

}  // namespace

BENCH(code_block_markdown_mount) { mount_case(b, true); }
BENCH(code_block_markdown_mount_italic) { mount_case(b, false); }
BENCH(code_block_markdown_layout) { layout_case(b, true); }
BENCH(code_block_markdown_layout_italic) { layout_case(b, false); }
BENCH(code_block_markdown_repaint) { repaint_case(b, true); }
BENCH(code_block_markdown_repaint_italic) { repaint_case(b, false); }

// Implementation files last (unity build).
#include "text/syntax.cpp"
#include "unity_ui.inc"
