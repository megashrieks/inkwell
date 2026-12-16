#pragma once
#include "ui/components/button.h"
#include "ui/gesture.h"
#include "ui/paint.h"

namespace iw::ui::components {

struct CarouselProps {
  u32 count;
  Str label = "Slides";
  Str classes;
};

namespace detail {
struct CarouselPosition {
  Document* doc = nullptr;
  Ref<Element*> track;
  StateHandle<u32> revision;
  u32 index = 0, count = 0;
  u64 selected_key = 0;
  f32 origin = 0, position = 0, sign = -1;
  f64 duration = 300;
  bool moving = false, settling = false, restore_focus = false;

  f32 drag_position(const DragInfo& d, const ElementSpace& viewport, f32 width) const {
    return origin + sign * gfx::apply_vector(viewport.to_local, d.pos - d.start).x / width;
  }
  bool focus_in_track() const {
    Element* t = track.get();
    for (Element* e = doc ? doc->focus : nullptr; e; e = e->parent)
      if (e == t) return true;
    return false;
  }
  void offset(f32 px) {
    auto* e = track.get();
    if (!e || !__builtin_isfinite(px) || e->offset().x == px) return;
    e->set_offset({px, 0});
    mark_dirty(e, DirtyPaint);
  }
  void select(u32 i) {
    if (i == index) return;
    if (focus_in_track()) restore_focus = true;
    index = i;
    revision.set(revision.get() + 1);
  }
};

// The gesture's start/end renders belong to the viewport, not to the app's slide builder.
inline Node* carousel_viewport(const Ref<CarouselPosition>& ref) {
  auto& s = ref.get();
  Drag drag = use_drag({
      .axis = DragAxis::X, .disabled = s.count < 2,
      .on_start = [ref](const DragInfo& d) {
        auto& s = ref.get();
        auto* t = s.track.get();
        if (!t || !t->style || s.count < 2) return;
        auto viewport = element_space(d.el, s.doc), track = element_space(t, s.doc);
        f32 width = t->rect.w();
        if (!viewport.ok || !track.ok || width <= 0) return;
        s.sign = t->style->text.direction == Direction::Rtl ? 1.f : -1.f;
        V2 start = gfx::apply(viewport.to_local, gfx::apply(track.to_window, {}));
        f32 origin = s.sign * start.x / width;
        if (!__builtin_isfinite(origin)) return;
        s.origin = origin;
        s.moving = true;
      },
      .on_move = [ref](const DragInfo& d) {
        auto& s = ref.get();
        if (!s.moving || !s.track.get()) return;
        auto viewport = element_space(d.el, s.doc);
        f32 width = s.track.get()->rect.w();
        if (!viewport.ok || width <= 0) return;
        f32 raw = s.drag_position(d, viewport, width);
        if (!__builtin_isfinite(raw)) return;
        f32 position = rubber_band(raw, 0, (f32)(s.count - 1), 1);
        f32 px = (position - s.index) * s.sign * width;
        if (__builtin_isfinite(px)) s.offset(px);
      },
      .on_end = [ref](const DragInfo& d) {
        auto& s = ref.get();
        if (!s.moving || !s.track.get()) return;
        auto viewport = element_space(d.el, s.doc);
        auto* track = s.track.get();
        f32 width = track->rect.w();
        f32 velocity = viewport.ok ? gfx::apply_vector(viewport.to_local, d.velocity).x : 0;
        if (!__builtin_isfinite(velocity)) velocity = 0;
        u32 to = s.index;
        if (!d.cancelled && viewport.ok && width > 0) {
          f32 target = s.drag_position(d, viewport, width) + s.sign * fling_distance(velocity, kDecelerationFast) / width;
          if (__builtin_isfinite(target)) to = (u32)roundf(clamp(target, 0.f, (f32)(s.count - 1)));
        }
        f32 pos = width > 0 ? s.index + s.sign * track->offset().x / width : (f32)s.index;
        s.position = __builtin_isfinite(pos) ? pos : (f32)s.index;
        f64 dur = glide_ms((s.position - to) * width, velocity);
        s.duration = __builtin_isfinite(dur) ? dur : 300;
        s.moving = false;
        s.settling = true;
        s.offset(0);
        s.select(to);
      }});
  // Resolve the displayed position without a transition, then animate to the selection locally.
  auto revision = use_state(0u);
  use_layout_effect([ref, revision] {
    if (ref.get().settling) {
      ref.get().settling = false;
      revision.set(revision.get() + 1);
    }
  }, s.settling);
  f32 position = s.settling ? s.position : (f32)s.index;
  Node* track = div(drag.dragging || s.settling ?
      Str("flex w-full translate-x-(--slide-x) rtl:translate-x-(--slide-rtl)") :
      Str("flex w-full translate-x-(--slide-x) rtl:translate-x-(--slide-rtl) transition-transform "
          "duration-(--slide-ms) ease-[cubic-bezier(0.32,0.72,0,1)]"),
      children())->ref(s.track)->data("slot", "carousel-track")
        ->var("--slide-x", fmt("%g%%", -100.0 * position))->var("--slide-rtl", fmt("%g%%", 100.0 * position))
        ->var("--slide-ms", fmt("%gms", s.duration));
  return drag.bind(div("w-full overflow-clip select-none", track))->data("slot", "carousel-viewport");
}
}  // namespace detail

// Each slide fills the viewport. A flick projects the release position; Escape restores the selection.
// For a mutable list, key the returned content so the entire slide follows its item:
// Carousel({.count = days.len}, [&](u32 i) { return txt("", days[i].name)->key(days[i].id); });
template<typename F> Node* Carousel(const CarouselProps& p, F&& slide, Site site = Site()) {
  HookScope scope(site);
  auto ref = use_ref(detail::CarouselPosition{});
  auto& s = ref.get();
  s.doc = document();
  s.track = use_ref((Element*)nullptr);
  s.revision = use_state(0u);
  u32 last = p.count ? p.count - 1 : 0;
  if (s.count != p.count) {
    if (s.index > last && s.focus_in_track()) s.restore_focus = true;
    s.index = min(s.index, last);
    s.moving = s.settling = false;
    s.offset(0);
    s.count = p.count;
  }
  u32 index = s.index;
  auto go = [ref](bool next) {
    auto& s = ref.get();
    if (s.moving || !(next ? s.index + 1 < s.count : s.index != 0)) return;
    s.duration = 300;
    s.select(next ? s.index + 1 : s.index - 1);
  };
  auto items = repeat(p.count, [&](u32 i) {
    Node* child = slide(i);
    u64 key = child && (child->flags & NodeKeyed) ? child->key_value : i;
    if (i == index && s.selected_key != key) {
      if (s.focus_in_track()) s.restore_focus = true;
      s.selected_key = key;
    }
    Node* item = div("w-full shrink-0", child)->key(key)
        ->data("slot", "carousel-item")->role("group")->aria("roledescription", "slide")
        ->aria("label", fmt("%u of %u", i + 1, p.count))->aria("hidden", i == index ? Str("false") : Str("true"));
    if (i != index) item->attr("inert", "");
    return item;
  });
  use_layout_effect([ref] {
    auto& s = ref.get();
    if (!s.restore_focus) return;
    s.restore_focus = false;
    Element* t = s.track.get();
    Element* host = t && t->parent ? t->parent->parent : nullptr;
    if (host && s.doc && (!s.doc->focus || (s.focus_in_track() && is_inert(s.doc, s.doc->focus)))) focus(s.doc, host, true);
  }, s.revision.get(), p.count, s.selected_key);
  Node* viewport = component(detail::carousel_viewport, ref, items);
  auto control = [&](u32 next) {
    return Button({.variant = ButtonVariant::Outline, .size = ButtonSize::IconSm, .classes = "rounded-full",
                       .disabled = next ? index == last : index == 0, .on_click = [go, next] { go(next); }},
                  icon("rtl:rotate-180", next ? icons::ArrowRight : icons::ArrowLeft))
        ->attr("type", "button")->aria("label", next ? Str("Next slide") : Str("Previous slide"));
  };
  return div(detail::merge("flex w-full flex-col gap-3", p.classes), viewport,
                div("flex items-center justify-center gap-3", control(false),
                       txt("text-sm text-muted-foreground", p.count ? fmt("Slide %u of %u", index + 1, p.count)
                                                                         : Str("No slides"))->aria("live", "polite"),
                       control(true)))->role("region")->aria("label", p.label)->aria("roledescription", "carousel")
      ->data("slot", "carousel")->tab_index(0)->on_key_down([go, ref](Event& e) {
        if (e.current != e.target || (e.key != platform::Key::Left && e.key != platform::Key::Right)) return;
        auto* track = ref.get().track.get();
        bool rtl = track && track->style && track->style->text.direction == Direction::Rtl;
        go((e.key == platform::Key::Right) != rtl);
        e.prevent_default();
      });
}

}  // namespace iw::ui::components
