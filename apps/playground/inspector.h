#pragma once
// The element inspector: the element tree of the page (open elements list their children; a click
// selects, the chevron opens), the selected element's description, attributes and computed style,
// and the box model overlay over the page (margin, border, padding and content like browsers'
// devtools) for the element under the pointer while picking, else the element of the tree row under
// the pointer, else the selected one.
#include "style_view.h"
#include "tools.h"

namespace playground {

constexpr u32 kTreeRowMax = 400;

struct TreeRow {
  Element* el;
  u16 depth;
  bool open;
  bool kids;  // has children to list
};

// Whether el is still in doc (a row's element can be destroyed before the row renders again).
inline bool element_in_doc(const Document* doc, const Element* el) {
  for (Element* e = doc->root; e;) {
    if (e == el) return true;
    if (e->first) {
      e = e->first;
      continue;
    }
    while (e && !e->next) e = e->parent;
    if (e) e = e->next;
  }
  return false;
}

// The rows of the tree: the root, and the children of every open element, depth first; tool
// panels are left out.
inline u32 tree_rows(const Tools* t, Element* root, TreeRow* out, u32 max) {
  u32 n = 0;
  auto visible = [](Element* c) {
    while (c && find_attr(c, kToolAttr)) c = c->next;
    return c;
  };
  u16 depth = 0;
  for (Element* el = root; el && n < max;) {
    Element* child = visible(el->first);
    bool open = child && tools_expanded(t, el);
    out[n++] = {el, depth, open, child != nullptr};
    if (n == max) break;
    if (open) {
      el = child;
      ++depth;
      continue;
    }
    while (el != root) {
      if (Element* next = visible(el->next)) {
        el = next;
        break;
      }
      el = el->parent;
      --depth;
    }
    if (el == root) break;
  }
  return n;
}

constexpr Str kTreeRow =
    "flex h-6 w-full min-w-0 items-center gap-1 rounded-sm pr-2 pl-(--indent) text-left font-mono text-[11px] outline-none "
    "hover:bg-accent focus-visible:ring-2 focus-visible:ring-ring/50 data-[selected=true]:bg-primary/10 "
    "data-[selected=true]:text-foreground";
constexpr Str kTreeChevron =
    "size-3 shrink-0 text-muted-foreground transition-transform data-[state=open]:rotate-90 data-[kids=false]:invisible";

inline Node* tree_row(Tools* t, const TreeRow& r) {
  Element* el = r.el;
  bool text = el->tag == Tag::Text && is_text_node(el);
  char buf[96];
  TextBuf label(buf, sizeof buf);
  if (text) {
    label.put('"');
    label.put_clipped(el->text, 40);
    label.put('"');
  } else {
    describe_element(el, label);
  }
  bool selected = el == t->selected;
  return iw::ui::el(Tag::Button, kTreeRow,
               icon(kTreeChevron, icons::ChevronRight)
                   ->data("state", r.open ? Str("open") : Str("closed"))
                   ->data("kids", r.kids ? Str("true") : Str("false"))
                   ->on_click([t, el, open = r.open](Event& e) {
                     e.stop_propagation();
                     if (element_in_doc(&t->rt->doc, el)) tools_set_expanded(t, el, !open);
                   }),
               txt(text ? Str("truncate text-muted-foreground") : Str("truncate text-sky-700 dark:text-sky-300"), str(label.str())),
               el->child_count && !r.open ? txt("shrink-0 text-muted-foreground", fmt("%u", el->child_count)) : nullptr)
      ->key((u64)(uintptr_t)el)
      ->var("--indent", fmt("%upx", 4u + r.depth * 12u))
      ->attr("type", "button")
      ->data("selected", selected ? Str("true") : Str("false"))
      ->on_click([t, el] {
        if (element_in_doc(&t->rt->doc, el)) tools_select(t, el);
      })
      ->on_pointer_enter([t, el] {
        if (element_in_doc(&t->rt->doc, el)) tools_preview(t, el);
      })
      ->on_pointer_leave([t, el] {
        if (t->previewed == el) tools_preview(t, nullptr);
      })
      ->on_double_click([t, el, open = r.open] {
        if (element_in_doc(&t->rt->doc, el)) tools_set_expanded(t, el, !open);
      });
}

// The selected element: what it is, its classes and attributes, its computed style.
inline Node* element_details(Tools* t) {
  const Element* el = t->selected;
  if (!el)
    return txt("p-3 text-xs text-muted-foreground", "Pick an element on the page (the pointer button) or select a row of the tree.");
  char buf[96];
  TextBuf d(buf, sizeof buf);
  describe_element(el, d);
  BoxModel bm = box_model(el, &t->rt->doc);
  auto part = [&](Str classes, const char* name, Str value) {
    return div(classes, fmt("%s\n%.*s", name, (int)value.len(), value.ptr));
  };
  return div(
      "flex flex-col gap-2 p-3",
      txt("font-mono text-xs font-semibold", str(d.str()))->test_id("inspector-selected"),
      el->classes.len() ? code_line(el->classes) : nullptr,
      el->attrs().len ? div("flex flex-col",
                             map(el->attrs(), [&](const Attr& a, u32 i) {
                               return style_row(a.name, a.value.len() ? a.value : Str("(empty)"))->key(i);
                             }))
                    : nullptr,
      bm.valid ? div("grid grid-cols-4 gap-1 text-center font-mono text-[10px] whitespace-pre text-muted-foreground",
                        part("rounded-sm bg-[#f6b26b55] p-1", "margin", sides_text(bm.m[0], bm.m[1], bm.m[2], bm.m[3])),
                        part("rounded-sm bg-[#ffe59955] p-1", "border", sides_text(bm.b[0], bm.b[1], bm.b[2], bm.b[3])),
                        part("rounded-sm bg-[#93c47d55] p-1", "padding", sides_text(bm.p[0], bm.p[1], bm.p[2], bm.p[3])),
                        part("rounded-sm bg-[#6fa8dc55] p-1", "content",
                             fmt("%g x %g", (f64)bm.content.w(), (f64)bm.content.h())))
                     ->test_id("inspector-box")
               : nullptr,
      style_table(el, &t->rt->doc));
}

inline Node* InspectorPanel(const ToolProps& p) {
  Tools* t = p.tools;
  (void)use_signal(&t->inspector);
  ArenaScope scope(scratch());
  TreeRow* rows = arena_array<TreeRow>(scratch(), kTreeRowMax);
  u32 n = tree_rows(t, t->rt->doc.root, rows, kTreeRowMax);
  return div(
      "flex min-h-0 flex-1 flex-col",
      div("flex items-center gap-2 border-b px-3 py-2",
             Button({.variant = t->picking ? ButtonVariant::Default : ButtonVariant::Outline, .size = ButtonSize::Xs,
                         .on_click = [t] { tools_set_picking(t, !t->picking); }},
                    icon("", icons::MousePointer), t->picking ? Str("Picking...") : Str("Pick"))
                 ->aria("pressed", t->picking ? Str("true") : Str("false"))
                 ->test_id("inspector-pick"),
             txt("text-xs text-muted-foreground", fmt("%u rows", n)),
             div("flex-1"),
             t->selected ? Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::Xs, .on_click = [t] { tools_select(t, nullptr); }},
                                  "Clear")
                         : nullptr),
      div("min-h-0 flex-1 overflow-auto border-b p-1",
             map(Slice<const TreeRow>(rows, n), [&](const TreeRow& r) { return tree_row(t, r); }))
          ->role("tree")
          ->aria("label", "Elements")
          ->test_id("inspector-tree"),
      div("min-h-0 flex-1 overflow-auto", element_details(t))->test_id("inspector-details"));
}

// The box model over the page: four regions like browsers' devtools, and a label with the
// element's description and size.
constexpr Str kBoxColors[] = {
    "absolute top-(--y) left-(--x) h-(--h) w-(--w) bg-[#f6b26ba8]",  // margin
    "absolute top-(--y) left-(--x) h-(--h) w-(--w) bg-[#ffe599a8]",  // border
    "absolute top-(--y) left-(--x) h-(--h) w-(--w) bg-[#93c47d8c]",  // padding
    "absolute top-(--y) left-(--x) h-(--h) w-(--w) bg-[#6fa8dca8]",  // content
};

inline Node* box_strip(Rect r, u32 color, u32 key) {
  if (r.empty()) return nullptr;
  return div(kBoxColors[color])
      ->key(key)
      ->var("--x", fmt("%gpx", (f64)r.x0))
      ->var("--y", fmt("%gpx", (f64)r.y0))
      ->var("--w", fmt("%gpx", (f64)r.w()))
      ->var("--h", fmt("%gpx", (f64)r.h()));
}

// The ring between outer and inner as four strips (top, bottom, left, right).
inline Node* box_ring(Rect outer, Rect inner, u32 color) {
  u32 k = color * 4;
  return fragment(box_strip({outer.x0, outer.y0, outer.x1, inner.y0}, color, k),
                     box_strip({outer.x0, inner.y1, outer.x1, outer.y1}, color, k + 1),
                     box_strip({outer.x0, inner.y0, inner.x0, inner.y1}, color, k + 2),
                     box_strip({inner.x1, inner.y0, outer.x1, inner.y1}, color, k + 3));
}

inline Node* BoxModelOverlay(const ToolProps& p) {
  Tools* t = p.tools;
  (void)use_signal(&t->overlay);
  const BoxModel& bm = t->shown;
  Element* target = tools_overlay_target(t);
  if (!bm.valid || !target) return nullptr;
  char buf[96];
  TextBuf d(buf, sizeof buf);
  describe_element(target, d);
  f32 label_y = bm.margin.y0 >= 28 ? bm.margin.y0 - 26 : bm.margin.y1 + 4;
  return overlay::Portal({.tier = 1, .slot = "inspector-overlay"},
      div("pointer-events-none fixed inset-0", box_ring(bm.margin, bm.border, 0), box_ring(bm.border, bm.padding, 1),
             box_ring(bm.padding, bm.content, 2), box_strip(bm.content, 3, 16),
             div("absolute top-(--y) left-(--x) flex items-center gap-2 rounded-sm bg-foreground px-1.5 py-0.5 font-mono "
                    "text-[11px] whitespace-nowrap text-background shadow-md",
                    txt("font-semibold", str(d.str())),
                    txt("opacity-80", fmt("%g x %g", (f64)bm.border.w(), (f64)bm.border.h())))
                 ->key(17)
                 ->var("--x", fmt("%gpx", (f64)max(0.0f, bm.border.x0)))
                 ->var("--y", fmt("%gpx", (f64)max(0.0f, label_y))))
          ->attr(kToolAttr, "overlay")
          ->test_id("inspector-overlay"));
}

}  // namespace playground
