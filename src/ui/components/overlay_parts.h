#pragma once
// What the overlay components (dialog.h, popover.h, tooltip.h, hover_card.h, menu.h, select.h)
// share: the reference's asChild for triggers and close buttons, and the checks their dismissal handlers
// make on the events of the overlay primitives (ui/overlay.h).
#include "ui/anim.h"
#include "ui/components/common.h"
#include "ui/overlay.h"

namespace iw::ui::components::detail {

// The value of a node's attribute (null when it has none, or for other kinds of nodes).
inline const Attr* node_attr(const Node* n, Str name) {
  if (!n || n->kind != NodeKind::Element) return nullptr;
  const ElementNode* e = (const ElementNode*)n;
  for (u16 i = 0; i < e->attr_count; i++)
    if (e->attrs[i].name == name) return &e->attrs[i];
  return nullptr;
}

// The component's only child when it is an element other than text (the reference's asChild), else null.
inline const Node* only_element_child() {
  Slice<const Node* const> kids = children();
  const Node* only = nullptr;
  u32 count = 0;
  for (const Node* k : kids)
    if (k) {
      only = k;
      count++;
    }
  return count == 1 && only->kind == NodeKind::Element && only->tag != Tag::Text ? only : nullptr;
}

// A trigger's node (the reference's asChild): the component's only child when it is an element, copied to
// take the trigger's attributes and handlers (a Button keeps its look; as in the reference's Slot, the
// child's own data-slot wins), else a button with classes holding the children. Buttons get
// type="button" (the reference's triggers and close buttons): pressing one inside a form submits nothing.
inline Node* trigger_node(Str classes, Str slot) {
  const Node* only = only_element_child();
  Node* n;
  if (only) {
    n = clone(only);
    if (!node_attr(n, "data-slot")) n->data("slot", slot);
  } else {
    n = el(Tag::Button, classes, children())->data("slot", slot);
  }
  if (n->tag == Tag::Button && !node_attr(n, "type")) n->attr("type", "button");
  return n;
}

// Whether el is ancestor or inside it.
inline bool overlay_within(const Element* ancestor, const Element* el) {
  if (!ancestor) return false;
  for (const Element* p = el; p; p = p->parent)
    if (p == ancestor) return true;
  return false;
}

// A press with the secondary button, or a Control+primary press (macOS's secondary click): the reference's
// modal content is not dismissed by it (isRightClick).
inline bool secondary_press(const Event& e) {
  return e.button == platform::MouseButton::Right ||
         (e.button == platform::MouseButton::Left && (e.mods & platform::ModCtrl));
}

// The stack copy keeps inline captures alive if the handler unmounts its own hook.
inline void call_handler(Fn<void(Event&)> f, Event& e) {
  if (f) f(e);
}

// ---- Grace areas: the polygon a pointer may cross between a trigger and its content without
// closing it (the reference Tooltip's and Menu's pointer grace).

struct GraceArea {
  V2 points[8];
  u32 count = 0;
  bool active = false;
  // The pointer move that left (and made the area) is not checked against it: the reference starts
  // tracking from the next one (its listener attaches after the render the leave causes).
  bool armed = false;
};

// Whether p is inside the polygon (even-odd rule, the reference's isPointInPolygon).
inline bool grace_contains(const GraceArea& a, V2 p) {
  bool inside = false;
  for (u32 i = 0, j = a.count - 1; i < a.count; j = i++) {
    V2 pi = a.points[i], pj = a.points[j];
    if ((pi.y > p.y) != (pj.y > p.y) && p.x < (pj.x - pi.x) * (p.y - pi.y) / (pj.y - pi.y) + pi.x) inside = !inside;
  }
  return inside;
}

// The convex hull of n points (n <= 8), in place (the reference's getHull: a monotone chain).
inline void grace_hull(GraceArea* a, const V2* in, u32 n) {
  V2 p[8];
  for (u32 i = 0; i < n; i++) p[i] = in[i];
  for (u32 i = 1; i < n; i++)  // sorted by x, then y
    for (u32 j = i; j > 0 && (p[j - 1].x > p[j].x || (p[j - 1].x == p[j].x && p[j - 1].y > p[j].y)); j--) {
      V2 t = p[j];
      p[j] = p[j - 1];
      p[j - 1] = t;
    }
  auto turn = [](V2 r, V2 q, V2 s) { return (q.x - r.x) * (s.y - r.y) >= (q.y - r.y) * (s.x - r.x); };
  V2 upper[8], lower[8];
  u32 nu = 0, nl = 0;
  for (u32 i = 0; i < n; i++) {
    while (nu >= 2 && turn(upper[nu - 2], upper[nu - 1], p[i])) nu--;
    upper[nu++] = p[i];
  }
  if (nu) nu--;
  for (u32 i = n; i-- > 0;) {
    while (nl >= 2 && turn(lower[nl - 2], lower[nl - 1], p[i])) nl--;
    lower[nl++] = p[i];
  }
  if (nl) nl--;
  a->count = 0;
  if (nu == 1 && nl == 1 && upper[0] == lower[0]) {
    a->points[a->count++] = upper[0];
    return;
  }
  for (u32 i = 0; i < nu; i++) a->points[a->count++] = upper[i];
  for (u32 i = 0; i < nl; i++) a->points[a->count++] = lower[i];
}

// The area from where the pointer left `from` (exit) to the target box: the exit point padded 5
// px back into `from` on the side it left by, and the target's corners (the reference Tooltip's
// handleCreateGraceArea).
inline void grace_area_to(GraceArea* a, V2 exit, Rect from, Rect target) {
  f32 top = from.y0 - exit.y, bottom = from.y1 - exit.y, right = from.x1 - exit.x, left = from.x0 - exit.x;
  top = top < 0 ? -top : top;
  bottom = bottom < 0 ? -bottom : bottom;
  right = right < 0 ? -right : right;
  left = left < 0 ? -left : left;
  f32 m = min(min(top, bottom), min(right, left));
  constexpr f32 kPad = 5;
  V2 pts[6];
  if (m == left) {
    pts[0] = {exit.x + kPad, exit.y - kPad};
    pts[1] = {exit.x + kPad, exit.y + kPad};
  } else if (m == right) {
    pts[0] = {exit.x - kPad, exit.y - kPad};
    pts[1] = {exit.x - kPad, exit.y + kPad};
  } else if (m == top) {
    pts[0] = {exit.x - kPad, exit.y + kPad};
    pts[1] = {exit.x + kPad, exit.y + kPad};
  } else {
    pts[0] = {exit.x - kPad, exit.y - kPad};
    pts[1] = {exit.x + kPad, exit.y - kPad};
  }
  pts[2] = {target.x0, target.y0};
  pts[3] = {target.x1, target.y0};
  pts[4] = {target.x1, target.y1};
  pts[5] = {target.x0, target.y1};
  grace_hull(a, pts, 6);
  a->active = true;
  a->armed = false;
}

}  // namespace iw::ui::components::detail
