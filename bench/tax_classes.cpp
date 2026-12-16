// Abstraction tax: class strings to styles. The cascade (ui/cascade.h resolve_styles: compiled
// class sets, rule matching, inheritance, theme tokens, the style cache) against hand-filled Style
// structs assigned by pointer, the layer below it. Both sides run on their own copy of the list
// scene (bench/scenes.h, 10k rows) and must end with the same interned style on every element:
//   tax_classes_select   24 visible rows switch between two class literals (selected: bg-accent
//                        text-accent-foreground) and back
//   tax_classes_theme    the theme switch (#155): every element's style for the other theme
#include "tax.h"

using namespace iw;
using namespace iw::bench;

namespace {

constexpr Classes kRowPlain = "flex h-8 items-center gap-2 rounded-sm px-2 text-sm hover:bg-accent hover:text-accent-foreground";
constexpr Classes kRowSelected =
    "flex h-8 items-center gap-2 rounded-sm px-2 text-sm hover:bg-accent hover:text-accent-foreground bg-accent "
    "text-accent-foreground";
constexpr u32 kSelectRows = 24;

Scene* list_scene() {
  Scene* s = heap_new<Scene>(SceneKind::List);
  s->settle();
  return s;
}

// Same style pointers on every element of both scenes (they have the same shape).
bool same_styles(Scene* a, Scene* h) {
  Array<Element*> x, y;
  collect_elements(a->rt.doc.root, &x);
  collect_elements(h->rt.doc.root, &y);
  if (x.len != y.len) return false;
  for (u32 i = 0; i < x.len; i++)
    if (x[i]->style != y[i]->style) {
      printf("    element %u (tag %u) differs\n", i, (u32)x[i]->tag);
      const u8* p = (const u8*)x[i]->style;
      const u8* q = (const u8*)y[i]->style;
      for (u32 k = 0; k < sizeof(Style); k++)
        if (p[k] != q[k]) printf("      byte %u: %02x vs %02x (layout %u text %u background %u)\n", k, p[k], q[k],
                                 (u32)offsetof(Style, layout), (u32)offsetof(Style, text), (u32)offsetof(Style, background));
      return false;
    }
  return true;
}

}  // namespace

BENCH(tax_classes_select) {
  Scene* s = list_scene();
  Scene* t = list_scene();
  Element* rows_a[kSelectRows];
  Element* rows_h[kSelectRows];
  Element* row = s->by_id("list")->first;
  Element* row_h = t->by_id("list")->first;
  for (u32 i = 0; i < kSelectRows; i++, row = row->next, row_h = row_h->next) {
    rows_a[i] = row;
    rows_h[i] = row_h;
  }
  // The hand side's styles: the plain row and its version text as they are, the selected ones
  // filled by hand from them (the two fields the selection sets), interned once.
  const Style* row_plain = rows_h[0]->style;
  const Style* text_plain = rows_h[0]->first->next->style;
  Style r = *row_plain;
  r.background = rgb(0xF4F4F5);
  r.text.color = rgb(0x18181B);
  r.text.placeholder = {r.text.color.r, r.text.color.g, r.text.color.b, r.text.placeholder.a};  // currentColor at half alpha
  const Style* row_selected = intern_style(r);
  Style v = *text_plain;
  v.text.color = rgb(0x18181B);
  v.text.placeholder = r.text.placeholder;
  const Style* text_selected = intern_style(v);

  bool on = false;
  auto abs = [&] {
    on = !on;
    for (Element* e : rows_a) {
      e->classes = on ? kRowSelected : kRowPlain;
      mark_dirty(e, DirtyStyle);
    }
    resolve_styles(&s->rt.doc);
    clear_dirty(s->rt.doc.root);
  };
  bool on_h = false;
  auto hand = [&] {
    on_h = !on_h;
    for (Element* e : rows_h) {
      e->style = on_h ? row_selected : row_plain;
      e->first->next->style = on_h ? text_selected : text_plain;
      mark_dirty(e, DirtyPaint);
    }
    clear_dirty(t->rt.doc.root);
  };
  bool ok = true;
  for (u32 i = 0; i < 4 && ok; i++) {
    abs();
    hand();
    ok = same_styles(s, t);
  }
  b.pair(abs, hand, [&] { return ok; });
  // The elements' references count the styles they were resolved to: those go back before teardown.
  for (Element* e : rows_h) {
    e->style = row_plain;
    e->first->next->style = text_plain;
  }
  heap_delete(t);
  heap_delete(s);
}

BENCH(tax_classes_theme) {
  Scene* s = list_scene();
  Scene* t = list_scene();
  // The hand side's table: each element's style in both themes, filled once (here from a
  // resolution of its own copy: the switch is what the case measures).
  Array<Element*> els;
  collect_elements(t->rt.doc.root, &els);
  Array<const Style*> light, dark;
  // intern_style pins them (the same pointers): the hand side holds them without references.
  for (Element* e : els) light.push(intern_style(*e->style));
  iw::ui::detail::replace_root_element_classes(t->rt.ui, kSceneDark);
  resolve_styles(&t->rt.doc);
  clear_dirty(t->rt.doc.root);
  for (Element* e : els) dark.push(intern_style(*e->style));
  iw::ui::detail::replace_root_element_classes(t->rt.ui, kSceneLight);
  resolve_styles(&t->rt.doc);
  clear_dirty(t->rt.doc.root);

  bool on = false;
  auto abs = [&] {
    on = !on;
    iw::ui::detail::replace_root_element_classes(s->rt.ui, on ? kSceneDark : kSceneLight);
    resolve_styles(&s->rt.doc);
    clear_dirty(s->rt.doc.root);
  };
  bool on_h = false;
  auto hand = [&] {
    on_h = !on_h;
    const Style* const* to = on_h ? dark.data : light.data;
    for (u32 i = 0; i < els.len; i++) {
      if (els[i]->style == to[i]) continue;
      els[i]->style = to[i];
      mark_dirty(els[i], DirtyPaint);
    }
    clear_dirty(t->rt.doc.root);
  };
  bool ok = true;
  for (u32 i = 0; i < 4 && ok; i++) {
    abs();
    hand();
    ok = same_styles(s, t);
  }
  b.metric("elements", els.len);
  b.pair(abs, hand, [&] { return ok; });
  // The elements' references count the styles they were resolved to: those go back before teardown.
  for (u32 i = 0; i < els.len; i++) els[i]->style = light[i];
  heap_delete(t);
  heap_delete(s);
}

#include "unity_ui.inc"
