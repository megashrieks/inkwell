#pragma once
// A splitter changes only its two neighbors. Weights describe the share of space left
// after the handles; sizes stay proportional when the parent resizes. Panel slots are
// positional, so keep their order stable. Give the group or its parent a definite
// height. Plain arrow keys move the focused divider in the visual direction; Home
// and End collapse one neighbor. Its content stays mounted but out of the tab order.
// A dragged divider holds its two panels until release or a change of axis. A divider with
// no space to split, or whose pair is held, reports a read-only range.
// Nest a group for a split on the other axis.
//
//   ResizablePanel panels[] = {{"Preview", preview, 2}, {"Details", details, 1}};
//   return ResizablePanelGroup({.classes = "h-48"}, panels);
#include "ui/components/numeric_attr.h"
#include "ui/components/roving_focus.h"
#include "ui/gesture.h"
#include "ui/paint.h"

namespace iw::ui::components {

struct ResizablePanel {
  Str label;
  Node* content;
  f32 default_weight = 1;  // positive relative weight, e.g. 2:1; invalid values use 1
};

struct ResizableGroupProps {
  Orientation orientation = Orientation::Horizontal;
  Str classes;
};

namespace detail {
template<usize N> struct ResizeWeights { f32 values[N]; };

struct ResizePress {
  f32 before, after, span;
  V2 axis;
  bool active;
};
// One press per divider in this group. A new panel count replaces this typed ref with the weights.
template<usize N> struct ResizeDrags {
  Document* doc;
  bool vertical;
  ResizePress press[N - 1];
};

template<usize N> struct ResizePair {
  StateHandle<ResizeWeights<N>> weights;
  Ref<ResizeDrags<N>> drags;
  u32 index, vertical;

  f32 before() const { return weights.get().values[index]; }
  f32 after() const { return weights.get().values[index + 1]; }
  void assign(f32 first, f32 second) const {
    if (before() == first && after() == second) return;
    // A synchronous frame request must never observe a half-updated pair.
    weights.update([&](auto& all) {
      all.values[index] = first;
      all.values[index + 1] = second;
    });
  }

  void set(f32 weight, f32 total) const {
    f32 w = clamp(weight, 0.f, total);
    assign(w, total - w);
  }

  ResizePress* press() const {
    ResizeDrags<N>* d = drags.ptr();
    return d ? &d->press[index] : nullptr;
  }
  bool held() const {
    ResizeDrags<N>* d = drags.ptr();
    return !d || d->press[index].active || (index > 0 && d->press[index - 1].active) ||
           (index + 2 < N && d->press[index + 1].active);
  }
};

// Project a window displacement onto the axis along which the preceding pane grows. Like flex
// layout: a reversed direction, or right to left in a row, runs the other way.
inline V2 resize_axis(Element* handle, Document* doc, bool vertical) {
  Element* group = handle->parent;
  ElementSpace space = element_space(group, doc);
  if (!space.ok || !group->style) return {};
  FlexDirection dir = group->style->layout.flex_direction;
  bool row = dir == FlexDirection::Row || dir == FlexDirection::RowReverse;
  bool reverse = dir == FlexDirection::RowReverse || dir == FlexDirection::ColumnReverse;
  if (row && group->style->text.direction == Direction::Rtl) reverse = !reverse;
  f32 sign = reverse ? -1.f : 1.f;
  const gfx::Xform& m = space.to_local;
  return vertical ? V2{m.b * sign, m.d * sign} : V2{m.a * sign, m.c * sign};
}

template<usize N> void resize_drag(ResizePair<N> pair, const DragInfo& i, bool end) {
  ResizePress* at = pair.press();
  if (!at || !at->active) return;
  ResizePress p = *at;
  if (end) at->active = false;
  if (i.cancelled) {
    // Nobody else changed the pair meanwhile; never restore one with no space to reopen.
    if (p.before + p.after > 0) pair.assign(p.before, p.after);
  } else if (p.span > 0) {
    f32 delta = p.axis.x * i.offset.x + p.axis.y * i.offset.y;
    pair.set(p.before + delta / p.span * (p.before + p.after), p.before + p.after);
  }
}

template<usize N> Node* resize_handle(ResizePair<N> pair, Str label, Str panel_id) {
  Drag d = use_drag({.threshold = 0,
                         .on_start = [pair](const DragInfo& i) {
                           ResizePress* p = pair.press();
                           if (!p || pair.held()) return;
                           Rect a = i.el->prev->rect, b = i.el->next->rect;
                           *p = {.before = pair.before(), .after = pair.after(),
                                 .span = pair.vertical ? a.h() + b.h() : a.w() + b.w(),
                                 .axis = resize_axis(i.el, pair.drags.get().doc, pair.vertical),
                                 .active = true};
                         },
                         .on_move = [pair](const DragInfo& i) { resize_drag(pair, i, false); },
                         .on_end = [pair](const DragInfo& i) { resize_drag(pair, i, true); }});
  f32 total = pair.before() + pair.after();
  Node* n = div(pair.vertical
                       ? Str("flex h-2 shrink-0 cursor-row-resize items-center justify-center bg-muted hover:bg-primary/20 focus-visible:ring-1 focus-visible:ring-ring")
                       : Str("flex w-2 shrink-0 cursor-col-resize items-center justify-center bg-muted hover:bg-primary/20 focus-visible:ring-1 focus-visible:ring-ring"),
                   div(pair.vertical ? Str("h-px w-5 bg-muted-foreground") : Str("h-5 w-px bg-muted-foreground")))
                ->attr("data-slot", "resizable-handle")->role("separator")->tab_index(0)
                ->attr("aria-orientation", pair.vertical ? Str("horizontal") : Str("vertical"))
                ->attr("aria-controls", panel_id)->attr("aria-label", str(label))
                ->attr("aria-valuemin", "0")->attr("aria-valuemax", "100")
                ->attr("aria-valuenow", byte_decimal(total > 0 ? (u8)roundf(100 * pair.before() / total) : 0));
  if (total <= 0 || pair.held()) n->attr("aria-readonly", "true");
  n->on_key_down([pair](Event& e) {
    using platform::Key;
    if (e.mods & (platform::ModAlt | platform::ModCtrl | platform::ModShift | platform::ModSuper)) return;
    f32 w = pair.before(), sum = w + pair.after();
    if (e.key == Key::Home) w = 0;
    else if (e.key == Key::End) w = sum;
    else {
      if (e.key != Key::Up && e.key != Key::Down && e.key != Key::Left && e.key != Key::Right) return;
      V2 axis = resize_axis(e.current, pair.drags.get().doc, pair.vertical);
      bool y = fabsf(axis.y) > fabsf(axis.x);
      f32 direction = y ? axis.y : axis.x;
      if (e.key == (y ? Key::Up : Key::Left)) direction = -direction;
      else if (e.key != (y ? Key::Down : Key::Right)) return;
      if (!direction) return;
      w += (direction > 0 ? 0.05f : -0.05f) * sum;
    }
    e.prevent_default();
    e.stop_propagation();
    if (!pair.held()) pair.set(w, sum);
  });
  // An assistive technology sets the position (aria-valuenow, percent of the pair): exactly, not
  // as arrow keys.
  n->on(EventType::SetRange, [pair](Event& e) {
    f32 sum = pair.before() + pair.after();
    if (sum <= 0 || pair.held()) return;
    e.prevent_default();
    pair.set((f32)(clamp(e.value, 0.0, 100.0) / 100) * sum, sum);
  });
  return d.bind(n);
}
}  // namespace detail

template<usize N> Node* ResizablePanelGroup(const ResizableGroupProps& props,
                                            const ResizablePanel (&panels)[N], Site site = Site()) {
  static_assert(N >= 2, "ResizablePanelGroup needs at least two panels to resize");
  HookScope scope(site);
  bool vertical = props.orientation == Orientation::Vertical;
  auto weights = use_state_with([&] {
    detail::ResizeWeights<N> init{};
    f32 largest = 0;
    for (usize i = 0; i < N; ++i) {
      f32 w = panels[i].default_weight;
      init.values[i] = isfinite(w) && w > 0 ? w : 1.f;
      largest = max(largest, init.values[i]);
    }
    for (f32& w : init.values) w /= largest;
    return init;
  });
  auto drags = use_ref(detail::ResizeDrags<N>{});
  auto& d = drags.get();
  d.doc = document();
  if (d.vertical != vertical) {
    for (auto& press : d.press) press.active = false;
    d.vertical = vertical;
  }
  // Siblings at one call site have distinct weight slots. Adding a divider to one must not
  // shift the next group's panel ids or rebind the next group's in-flight drag callbacks.
  HookScope group({site.file, site.line, weights.index});
  Node** children = alloc<Node*>(2 * N - 1);
  f32 sum = 0;
  for (f32 w : weights.get().values) sum += w;
  for (usize i = 0; i < N; ++i) {
    Str id = use_id();
    f32 w = weights.get().values[i];
    Node* content = panels[i].content ? div(w > 0 ? Str("contents") : Str("hidden"), panels[i].content) : nullptr;
    // Percent bases sum to 100; shrinking in proportion to them leaves each pane its weight's
    // share of the space after the handles. A live number: dragging interns no style.
    children[2 * i] = div("grow-0 shrink basis-(--panel-size) min-h-0 min-w-0 overflow-hidden", content)
                          ->style_num("--panel-size", 100 * w / sum, Unit::Percent)
                          ->attr("id", id)->data("slot", "resizable-panel");
    if (!w) children[2 * i]->aria("hidden", "true");
    if (i + 1 < N)
      children[2 * i + 1] = detail::resize_handle<N>({weights, drags, (u32)i, vertical}, panels[i].label, id);
  }
  return div(detail::merge(vertical ? Str("flex size-full flex-col") : Str("flex size-full"), props.classes),
                Slice<Node*>(children, 2 * N - 1))
      ->data("slot", "resizable-panel-group")->data("orientation", vertical ? Str("vertical") : Str("horizontal"));
}

}  // namespace iw::ui::components
