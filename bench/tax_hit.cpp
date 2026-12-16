// Abstraction tax: hit testing and hover on the list scene (bench/scenes.h, 10k rows).
//   tax_hit_test    hit_test (ui/paint.h) at 64 points over the rows, against row arithmetic and
//                   the row's known item boxes (icon, version text, days text); both find the
//                   same element
//   tax_hit_hover   the pointer moving between two rows through Runtime::input (hit test, hover
//                   bits on the path, styles marked dirty) against a hand-written rect test and a
//                   hovered row index; one move per frame (the frame between moves is not timed)
//   tax_hit_hover_burst   the same moves without frames between them (the marks already set)
// The hand moves run 16 per iteration (the burst's moves too), reported per move.
#include "tax.h"

using namespace iw;
using namespace iw::bench;

namespace {

constexpr u32 kHitPoints = 64;
constexpr u32 kMoveSeq = 16;  // hand moves per iteration (one move takes nanoseconds): the ratio is steady from 16

Scene* list_scene() {
  Scene* s = heap_new<Scene>(SceneKind::List);
  s->settle();
  return s;
}

// What a hand-written list knows about its rows: their geometry and the text widths it measured.
struct HandRows {
  Element* list = nullptr;
  Array<Element*> rows;  // by index (the hand side's own row records)
  f32 top = 0, row_h = 32, x0 = 8, x1 = 1272, y0 = 48, y1 = 800, scroll = 0;

  Element* at(V2 p) const {
    if (p.x < 0 || p.y < y0 || p.y >= y1 || p.x >= 1280) return nullptr;
    if (p.x < x0 || p.x >= x1) return list;
    f32 y = p.y - top + scroll;
    if (y < 0) return list;
    u32 i = (u32)(y / row_h);
    if (i >= rows.len) return list;
    Element* r = rows[i];
    f32 ry = y - (f32)i * row_h;
    // The items: icon 16..32 x 8..24, version text 40.. x 6..26, days text ..1264 x 8..24.
    for (Element* c = r->first; c; c = c->next) {
      const Rect& b = c->rect;  // the row's own layout, read like a hand-written table of its boxes
      if (p.x >= b.x0 + x0 && p.x < b.x1 + x0 && ry >= b.y0 && ry < b.y1) return c;
    }
    return r;
  }
};

}  // namespace

BENCH(tax_hit_test) {
  Scene* s = list_scene();
  HandRows h;
  h.list = s->by_id("list");
  for (Element* r = h.list->first; r; r = r->next) h.rows.push(r);
  h.top = element_box(h.list->first, &s->rt.doc).border.y0;
  V2 pts[kHitPoints];
  for (u32 i = 0; i < kHitPoints; i++) {
    f32 xs[4] = {24, 50, 600, 1250};
    pts[i] = {xs[i & 3], 60 + (f32)(i / 4) * 45.5f};
  }
  bool ok = true;
  for (u32 i = 0; i < kHitPoints; i++) {
    Element* x = hit_test(&s->rt.doc, pts[i]).el;
    Element* y = h.at(pts[i]);
    if (x != y) {
      printf("    point (%.1f %.1f): hit_test %p (tag %u), hand %p (tag %u)\n", pts[i].x, pts[i].y, (void*)x, x ? (u32)x->tag : 0,
             (void*)y, y ? (u32)y->tag : 0);
      ok = false;
    }
  }
  Element* sink[kHitPoints];
  b.pair(
      [&] {
        for (u32 i = 0; i < kHitPoints; i++) sink[i] = hit_test(&s->rt.doc, pts[i]).el;
      },
      [&] {
        for (u32 i = 0; i < kHitPoints; i++) sink[i] = opaque(&h)->at(pts[i]);
      }, [&] { return ok; });
  keep((u64)(usize)sink[kHitPoints - 1]);
  heap_delete(s);
}

namespace {

// The pointer moving between two rows on both sides (tax_hit_hover*).
struct HoverPair {
  Scene* s = list_scene();
  Element* ra = s->by_id("row-a");
  Element* rb = s->by_id("row-b");
  V2 on = s->center(ra), off = s->center(rb);
  bool in = false;
  // The hand side: rows 32 px apart below the header and padding, one hovered index.
  f32 top = element_box(s->by_id("list")->first, &s->rt.doc).border.y0;
  i32 hovered = -1;
  u32 changes = 0;
  bool in_h = false;

  HoverPair() {
    s->send({.kind = platform::EventKind::MouseMove, .pos = off});
    s->frame();
  }
  ~HoverPair() { heap_delete(s); }
  void abs() {
    in = !in;
    s->send({.kind = platform::EventKind::MouseMove, .pos = in ? on : off});
  }
  void hand() {
    in_h = !in_h;
    V2 p = *opaque(in_h ? &on : &off);  // each event brings its own position
    i32 r = p.x >= 8 && p.x < 1272 && p.y >= 48 && p.y < 800 ? (i32)((p.y - top) / 32) : -1;
    if (r != hovered) {
      hovered = r;
      changes++;
    }
  }
  // Both sides hover the same row after each of a few moves (frames between them when framed); a
  // framed move starts from a document without invalidation.
  bool same(bool framed) {
    bool ok = true;
    for (u32 i = 0; i < 4 && ok; i++) {
      if (framed) {
        s->frame();
        ok = !s->rt.doc.root->dirty;
      }
      abs();
      hand();
      bool a_on = (ra->state & StateHover) != 0, b_on = (rb->state & StateHover) != 0;
      ok = ok && a_on == (hovered == 4) && b_on == (hovered == 5);
    }
    return ok;
  }
};

}  // namespace

// One move per frame, as the pointer moves: the frame that clears the move's invalidation runs
// between the timed moves, untimed.
BENCH(tax_hit_hover) {
  HoverPair* p = heap_new<HoverPair>();
  b.hand_ops = kMoveSeq;
  b.pair(steps([&] { p->s->frame(); }, [&] { p->abs(); }),
         [&] {
           for (u32 i = 0; i < kMoveSeq; i++) p->hand();
         },
         [&] { return p->same(true); });
  keep(p->changes);
  heap_delete(p);
}

// Moves without frames between them (several pointer events in one frame): the rows and their
// ancestors stay invalidated, so every move after the first finds its marks already set.
BENCH(tax_hit_hover_burst) {
  HoverPair* p = heap_new<HoverPair>();
  b.abs_ops = b.hand_ops = kMoveSeq;
  b.pair(
      [&] {
        for (u32 i = 0; i < kMoveSeq; i++) p->abs();
      },
      [&] {
        for (u32 i = 0; i < kMoveSeq; i++) p->hand();
      },
      [&] { return p->same(false); });
  keep(p->changes);
  heap_delete(p);
}
#include "unity_ui.inc"
