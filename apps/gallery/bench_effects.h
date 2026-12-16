#pragma once
#include "ui/runtime.h"
#include "ui/icons.h"

namespace gallery::effects {
using namespace iw;
using namespace iw::ui;

inline bool attr_is(Element* el, Str name, Str value) {
  const Attr* a = el ? find_attr(el, name) : nullptr;
  return a && a->value == value;
}
inline Element* find(Element* el, Str name, Str value) {
  if (!el || attr_is(el, name, value)) return el;
  for (Element* c = el->first; c; c = c->next)
    if (Element* hit = find(c, name, value)) return hit;
  return nullptr;
}

inline bool hovered(Element* row, Element* leaf) {
  for (; leaf; leaf = leaf->parent) if (leaf == row) return true;
  return false;
}
inline u32 visible_release_rows(Element* viewport, Document* doc, Element* (&rows)[8]) {
  ElementBox list = element_box(viewport, doc);
  Rect visible = intersect(intersect(list.padding, list.clip), {0, 0, doc->viewport.x, doc->viewport.y});
  Element* releases = viewport->first;
  u32 n = 0;
  for (Element* row = releases ? releases->first : nullptr; row && n < IW_COUNT(rows); row = row->next) {
    if (!row->first || row->first->tag != Tag::Icon || row->first->icon != icons::GitBranch) continue;
    Rect box = element_box(row, doc).border;
    if (visible.contains({(box.x0 + box.x1) * 0.5f, (box.y0 + box.y1) * 0.5f})) rows[n++] = row;
  }
  return n;
}

inline bool follows(V2 anchor_before, V2 anchor, V2 popup, V2 offset) {
  return fabsf(anchor.y - anchor_before.y) > 0.5f && fabsf(popup.x - anchor.x - offset.x) <= 1 &&
         fabsf(popup.y - anchor.y - offset.y) <= 1;
}

struct OpeningHeight {
  bool intermediate = false, progressed = false;
  f32 first = 0, last = 0, target = 0;
  void sample(f32 height, f32 natural) {
    if (!intermediate && height > 0.1f && height < natural - 0.5f) {
      first = height;
      intermediate = true;
    }
    if (intermediate && height > first + 0.1f) progressed = true;
    last = height;
    target = natural;
  }
  bool complete() const { return progressed && target > 0 && fabsf(last - target) <= 0.5f; }
};

// Check the primary heading and the actual demo inside the outlet, not the sidebar.
inline Element* first_heading(Element* el) {
  if (el->tag == Tag::H2) return el;
  for (Element* c = el->first; c; c = c->next)
    if (Element* h = first_heading(c)) return h;
  return nullptr;
}
inline bool page_is(Element* outlet, Str title) {
  Element* h = first_heading(outlet);
  if (!h || !(h->text == title || (h->first && h->first->text == title))) return false;
  bool badge = find(outlet, "data-slot", "badge") != nullptr;
  bool card = find(outlet, "data-slot", "card") != nullptr;
  if (title == "Badge") return badge && !card;
  if (title == "Card") return card && !badge;
  return !badge && !card && find(outlet, "href", "/badge");
}

inline bool painted_ring(const gpu::DrawList& dl, Rect b, f32 scale) {
  for (const gpu::Quad& q : dl.quads)
    if (q.kind == gpu::QuadShadow && q.u1 && !q.softness && !q.u0 && !q.v0 && q.color.a &&
        fabsf(q.x0 - b.x0 * scale) <= 1 && fabsf(q.x1 - b.x1 * scale) <= 1 &&
        fabsf(q.y0 - b.y0 * scale) <= 1 && fabsf(q.y1 - b.y1 * scale) <= 1) return true;
  return false;
}

// Whether the frame painted the focus ring of target: armed before the frame, it checks the draw
// list the frame submits (Runtime::on_paint). After the frame rt.dl is not that list: a render
// thread took it and handed back an older frame's.
struct RingProbe {
  Document* doc = nullptr;
  Element* target = nullptr;
  bool seen = false;
  void arm(Document* d, Element* el) {
    doc = d;
    target = el;
    seen = false;
  }
  void submitted(const gpu::DrawList& dl) {
    if (target) seen = painted_ring(dl, element_box(target, doc).border, doc->scale);
    target = nullptr;
  }
};
}  // namespace gallery::effects
