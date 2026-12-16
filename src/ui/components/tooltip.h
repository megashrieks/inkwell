#pragma once
// Tooltip (inkwell ui tooltip.tsx), with the behavior of the reference's Tooltip under it, on the overlay
// primitives (ui/overlay.h):
//   - TooltipProvider shares the delays of the tooltips below it: delay_duration from the pointer
//     resting on a trigger to its tooltip opening (the component: 0, the reference: 700), and skip_delay_duration:
//     after a tooltip closes, another one opens at once for that long (moving along a toolbar).
//     A Tooltip outside any provider has the registry's defaults on its own.
//   - The trigger opens its tooltip when the pointer moves over it (after the delay) or when it
//     takes the focus other than by a press (at once), and closes it when the focus leaves, when
//     it is pressed or clicked, with Escape, or when a scroll container holding it scrolls. It
//     is described by the tooltip while it is open (aria-describedby).
//   - The content (role="tooltip") renders in a portal into the top layer, anchored to the trigger
//     (side top, align center, side_offset 0 by default) with its arrow, data-side, data-align and
//     data-state: "delayed-open" (opened after the delay), "instant-open" or "closed" (animating
//     out, presence). It is hoverable: the pointer may cross from the trigger to it and back
//     through the grace area between them (the reference's pointer grace polygon) without it closing;
//     leaving the area closes it (disable_hoverable_content: leaving the trigger closes it).
//     Opening a tooltip closes any other open one. Focus moving does not dismiss it.
//
//   TooltipProvider({},  // once, around the app
//                   Tooltip({},
//                           TooltipTrigger({}, Button({.variant = ButtonVariant::Outline}, "Hover")),
//                           TooltipContent({}, el(Tag::P, "", "Add to library"))));
#include "ui/components/overlay_parts.h"
#include "ui/paint.h"

namespace iw::ui::components {

constexpr Str kTooltipContent =
    "z-50 w-fit origin-(--ui-tooltip-content-transform-origin) animate-in rounded-md bg-foreground px-3 py-1.5 "
    "has-[[data-slot=kbd]]:py-1 has-[[data-slot=kbd]]:ps-3 has-[[data-slot=kbd]]:pe-1 text-xs "
    "text-balance text-background shadow-sm fade-in-0 zoom-in-95 data-[side=bottom]:slide-in-from-top-2 "
    "data-[side=left]:slide-in-from-right-2 data-[side=right]:slide-in-from-left-2 data-[side=top]:slide-in-from-bottom-2 "
    "data-[state=closed]:animate-out data-[state=closed]:fade-out-0 data-[state=closed]:zoom-out-95";
constexpr Str kTooltipArrow = "z-50 size-2.5 translate-y-[calc(-50%_-_2px)] rotate-45 rounded-[2px] bg-foreground fill-foreground";

struct TooltipProviderProps {
  f64 delay_duration = 0;          // ms: the pointer on a trigger until its tooltip opens
  f64 skip_delay_duration = 300;   // ms after a tooltip closed during which the next opens at once
  bool disable_hoverable_content = false;  // leaving the trigger closes the tooltip (no grace area)
};

struct TooltipProps {
  overlay::Controlled<bool> open;  // set: the parent owns the state (on_open_change asks)
  bool default_open = false;
  Fn<void(bool open)> on_open_change;
  f64 delay_duration = -1;                              // >= 0: instead of the provider's
  overlay::Controlled<bool> disable_hoverable_content;  // set: instead of the provider's
};

// The only child when it is an element (asChild), else a button with these classes around the
// children. (No type="button": the reference leaves it, triggers are often links.)
struct TooltipTriggerProps {
  Str classes;
};

struct TooltipContentProps {
  Str classes;
  Side side = SideTop;
  overlay::AnchoredAlign align = overlay::AnchoredAlign::Center;
  f32 side_offset = 0;
  f32 align_offset = 0;
  bool avoid_collisions = true;
  overlay::Insets collision_padding;
  bool sticky_always = false;
  bool hide_when_detached = false;
  f32 arrow_padding = 0;
  // The accessible description instead of the content's text: a visually hidden element with
  // role="tooltip" holds it.
  Str aria_label;
  // Escape, a press outside: prevent_default keeps it open.
  Fn<void(Event&)> on_escape_key_down;
  Fn<void(Event&)> on_pointer_down_outside;
};

namespace detail {

// What a provider shares (its tooltips' delays).
struct TooltipProviderState {
  Ui* ui = nullptr;
  f64 skip_delay = 300;
  TimerId skip_timer;
  bool open_delayed = true;        // the next tooltip waits for the delay
  bool pointer_in_transit = false;  // the pointer crosses a grace area: triggers do not open
};

struct TooltipProviderContext {
  Ref<TooltipProviderState> state;  // index 0: no provider
  f64 delay = 0;
  bool disable_hoverable = false;
  bool operator==(const TooltipProviderContext& o) const {
    return state.index == o.state.index && state.gen == o.state.gen && delay == o.delay &&
           disable_hoverable == o.disable_hoverable;
  }
};
inline const Context<TooltipProviderContext> kTooltipProviderContext{};

// A tooltip's state between renders (its event handlers and timers reach it through a ref).
struct TooltipState {
  Ui* ui = nullptr;
  Document* doc = nullptr;
  Ref<TooltipProviderState> provider;  // the provider's, or the tooltip's own
  overlay::ControllableSetter<bool> set;
  Ref<Element*> trigger, content;
  Fn<void(bool)> on_open_change;
  f64 delay = 0;
  TimerId open_timer;
  GraceArea grace;
  bool open = false;
  bool was_delayed = false;  // it opened after the delay (data-state="delayed-open")
  bool hoverable = true;
  bool pointer_move_opened = false;
  bool pointer_down = false;  // pressed: the focus that follows does not open it
};

struct TooltipContext {
  Ref<TooltipState> state;
  Str content_id;
  bool open = false;
  bool was_delayed = false;
  bool operator==(const TooltipContext& o) const {
    return state.index == o.state.index && state.gen == o.state.gen && content_id == o.content_id && open == o.open &&
           was_delayed == o.was_delayed;
  }
};
inline const Context<TooltipContext> kTooltipContext{};

// The open tooltip: opening another one closes it (the reference's document-wide "tooltip.open"). One UI
// thread; a stale ref (an unmounted tooltip) reaches nothing.
inline Ref<TooltipState> g_open_tooltip;

inline Str tooltip_state_name(bool open, bool was_delayed) {
  return open ? (was_delayed ? Str("delayed-open") : Str("instant-open")) : Str("closed");
}

inline void tooltip_clear_timer(TooltipState* t) {
  if (t->open_timer.index) t->ui->clear_timer(t->open_timer);
  t->open_timer = {};
}

inline void tooltip_open(Ref<TooltipState> r) {
  TooltipState* t = r.ptr();
  if (!t) return;
  tooltip_clear_timer(t);
  t->was_delayed = false;
  auto set = t->set;
  set(true);
}

inline void tooltip_close(Ref<TooltipState> r) {
  TooltipState* t = r.ptr();
  if (!t) return;
  tooltip_clear_timer(t);
  auto set = t->set;
  set(false);
}

inline void tooltip_delayed_open(Ref<TooltipState> r) {
  TooltipState* t = r.ptr();
  if (!t) return;
  tooltip_clear_timer(t);
  t->open_timer = t->ui->set_timeout(
      [r] {
        TooltipState* s = r.ptr();
        if (!s) return;
        s->open_timer = {};
        s->was_delayed = true;
        auto set = s->set;
        set(true);
      },
      t->delay);
}

// The open state changed (use_controllable_state's on_change): the provider's delays, the other
// open tooltip, the user's callback.
inline void tooltip_changed(Ref<TooltipState> r, bool open) {
  TooltipState* t = r.ptr();
  if (!t) return;
  TooltipProviderState* ps = t->provider.ptr();
  bool skip = ps && ps->skip_delay > 0;
  if (open) {
    if (skip && ps->skip_timer.index) {
      ps->ui->clear_timer(ps->skip_timer);
      ps->skip_timer = {};
    }
    if (skip) ps->open_delayed = false;
    Ref<TooltipState> other = g_open_tooltip;
    g_open_tooltip = r;
    if (!(other.index == r.index && other.gen == r.gen)) tooltip_close(other);
  } else {
    bool was_active = g_open_tooltip.index == r.index && g_open_tooltip.gen == r.gen;
    if (was_active) g_open_tooltip = {};
    TooltipState* active = g_open_tooltip.ptr();
    bool same_provider_open = active && active->provider.index == t->provider.index && active->provider.gen == t->provider.gen;
    if (skip && !same_provider_open) {
      if (ps->skip_timer.index) {
        ps->ui->clear_timer(ps->skip_timer);
        ps->skip_timer = {};
      }
      Ref<TooltipProviderState> pr = t->provider;
      ps->skip_timer = ps->ui->set_timeout(
          [pr] {
            if (TooltipProviderState* s = pr.ptr()) {
              s->open_delayed = true;
              s->skip_timer = {};
            }
          },
          ps->skip_delay);
    }
  }
  // Closing another tooltip above or invoking on_open_change may synchronously unmount r.
  if (TooltipState* cur = r.ptr(); cur && cur->on_open_change) {
    auto notify = cur->on_open_change;
    notify(open);
  }
}

// The pointer left from (a trigger or the content) at exit toward to: the grace area between them.
inline void tooltip_grace(TooltipState* t, V2 exit, Element* from, Element* to) {
  TooltipProviderState* ps = t->provider.ptr();
  if (!from || !to) return;
  grace_area_to(&t->grace, exit, element_box(from, t->doc).border, element_box(to, t->doc).border);
  if (ps) ps->pointer_in_transit = true;
}

inline void tooltip_grace_end(TooltipState* t) {
  t->grace.active = false;
  if (TooltipProviderState* ps = t->provider.ptr()) ps->pointer_in_transit = false;
}

// <TooltipProvider>: the delays of the tooltips below.
inline Node* TooltipProvider(const TooltipProviderProps& p) {
  Ref<detail::TooltipProviderState> state = use_ref(detail::TooltipProviderState{});
  if (detail::TooltipProviderState* s = state.ptr()) {
    s->ui = &current_ui();
    s->skip_delay = p.skip_delay_duration;
  }
  Ui* u = &current_ui();
  use_effect([state, u] {
    return [state, u] {
      if (detail::TooltipProviderState* s = state.ptr(); s && s->skip_timer.index) u->clear_timer(s->skip_timer);
    };
  });
  detail::TooltipProviderContext c{state, p.delay_duration, p.disable_hoverable_content};
  return provide(detail::kTooltipProviderContext, c, children());
}

// <Tooltip>: its children hold a TooltipTrigger and a TooltipContent.
inline Node* Tooltip(const TooltipProps& p) {
  const detail::TooltipProviderContext& pc = use_context(detail::kTooltipProviderContext);
  Ref<TooltipState> state = use_ref(TooltipState{});
  Ref<detail::TooltipProviderState> own = use_ref(detail::TooltipProviderState{});
  Ref<Element*> trigger = use_ref<Element*>(nullptr);
  overlay::Controllable<bool> open = overlay::use_controllable_state(
      p.open, p.default_open, Fn<void(bool)>([state](bool v) { detail::tooltip_changed(state, v); }));
  Str content_id = use_id();
  TooltipState* t = state.ptr();
  if (t) {
    t->ui = &current_ui();
    t->doc = document();
    t->provider = pc.state.index ? pc.state : own;
    if (detail::TooltipProviderState* o = own.ptr()) {  // no provider: the registry's defaults
      o->ui = &current_ui();
      o->skip_delay = 300;
    }
    t->set = open.set;
    t->trigger = trigger;
    t->on_open_change = p.on_open_change;
    t->delay = p.delay_duration >= 0 ? p.delay_duration : pc.state.index ? pc.delay : 0;
    t->hoverable = !(p.disable_hoverable_content.set ? p.disable_hoverable_content.value : pc.disable_hoverable);
    t->open = open.value;
  }
  Ui* u = &current_ui();
  use_effect([state, own, u] {
    return [state, own, u] {
      if (TooltipState* s = state.ptr(); s && s->open_timer.index) u->clear_timer(s->open_timer);
      if (detail::TooltipProviderState* o = own.ptr(); o && o->skip_timer.index) u->clear_timer(o->skip_timer);
    };
  });
  detail::TooltipContext c{state, content_id, open.value, t && t->was_delayed};
  return provide(detail::kTooltipContext, c, children());
}

// <TooltipTrigger>: opens and closes its tooltip (see the top).
inline Node* TooltipTrigger(const TooltipTriggerProps& p) {
  const detail::TooltipContext& c = use_context(detail::kTooltipContext);
  Ref<TooltipState> r = c.state;
  TooltipState* t = r.ptr();
  const Node* only = detail::only_element_child();
  Node* n = only ? clone(only) : el(Tag::Button, p.classes, children());
  if (!detail::node_attr(n, "data-slot")) n->data("slot", "tooltip-trigger");
  if (t) n->ref(t->trigger);
  if (c.open) n->aria("describedby", c.content_id);
  return n->data("state", detail::tooltip_state_name(c.open, c.was_delayed))
      ->on(EventType::PointerMove,
           [r](Event&) {
             TooltipState* s = r.ptr();
             if (!s || s->pointer_move_opened) return;
             detail::TooltipProviderState* ps = s->provider.ptr();
             if (ps && ps->pointer_in_transit) return;
             s->pointer_move_opened = true;
             if (!ps || ps->open_delayed) detail::tooltip_delayed_open(r);
             else detail::tooltip_open(r);
           })
      ->on(EventType::PointerLeave,
           [r](Event& e) {
             TooltipState* s = r.ptr();
             if (!s) return;
             bool hoverable = s->hoverable;
             if (hoverable && s->open) detail::tooltip_grace(s, e.pos, s->trigger.get(), s->content.get());
             s->pointer_move_opened = false;
             if (!hoverable) detail::tooltip_close(r);
             else detail::tooltip_clear_timer(s);  // left before it opened
           })
      ->on(EventType::PointerDown,
           [r](Event&) {
             TooltipState* s = r.ptr();
             if (!s) return;
             bool was_open = s->open;
             s->pointer_down = true;
             if (was_open) detail::tooltip_close(r);
           })
      ->on(EventType::Focus,
           [r](Event&) {
             TooltipState* s = r.ptr();
             if (!s) return;
             bool from_pointer = s->pointer_down;
             s->pointer_down = false;
             if (!from_pointer) detail::tooltip_open(r);
           })
      ->on(EventType::Blur,
           [r](Event&) {
             if (TooltipState* s = r.ptr()) s->pointer_down = false;
             detail::tooltip_close(r);
           })
      ->on(EventType::Click, [r](Event&) { detail::tooltip_close(r); });
}

// <TooltipContent>: the tooltip, its children and the arrow.
inline Node* TooltipContent(const TooltipContentProps& p) {
  struct Callbacks {
    Fn<void(Event&)> on_escape_key_down, on_pointer_down_outside;
  };
  const detail::TooltipContext& c = use_context(detail::kTooltipContext);
  Ref<TooltipState> r = c.state;
  PresenceState pr = use_presence(c.open);
  // The grace area reaches the content through the presence ref (the content's element).
  if (TooltipState* t = r.ptr()) t->content = pr.ref;
  Ref<Callbacks> on = use_ref(Callbacks{});
  if (Callbacks* cb = on.ptr()) *cb = {p.on_escape_key_down, p.on_pointer_down_outside};
  overlay::Layer* layer = overlay::use_dismissable_layer(
      pr.ref,
      {.open = pr.open,
       .on_escape_key_down =
           [on](Event& e) {
             if (Callbacks* cb = on.ptr()) detail::call_handler(cb->on_escape_key_down, e);
           },
       .on_pointer_down_outside =
           [on](Event& e) {
             if (Callbacks* cb = on.ptr()) detail::call_handler(cb->on_pointer_down_outside, e);
           },
       .on_focus_outside = [](Event& e) { e.prevent_default(); },
       .on_dismiss = [r] { detail::tooltip_close(r); }});
  // While open: a scroll container holding the trigger scrolls, it closes; the pointer leaving the
  // grace area closes it, entering the trigger or the content ends the area.
  Document* doc = document();
  bool open = pr.open;
  use_effect(
      [doc, r, open]() -> Fn<void()> {
        if (!open) return nullptr;
        u32 scroll = add_document_listener(
            doc, EventType::Scroll,
            [r](Event& e) {
              TooltipState* s = r.ptr();
              if (s && detail::overlay_within(e.target, s->trigger.get())) detail::tooltip_close(r);
            },
            true);
        u32 move = add_document_listener(
            doc, EventType::PointerMove,
            [r](Event& e) {
              TooltipState* s = r.ptr();
              if (!s || !s->grace.active) return;
              if (!s->grace.armed) {
                s->grace.armed = true;
                return;
              }
              if (detail::overlay_within(s->trigger.get(), e.target) || detail::overlay_within(s->content.get(), e.target)) {
                detail::tooltip_grace_end(s);
              } else if (!detail::grace_contains(s->grace, e.pos)) {
                detail::tooltip_grace_end(s);
                detail::tooltip_close(r);
              }
            },
            true);
        return [doc, r, scroll, move] {
          remove_document_listener(doc, scroll);
          remove_document_listener(doc, move);
          if (TooltipState* s = r.ptr()) detail::tooltip_grace_end(s);
        };
      },
      open);
  if (!pr.mounted) return nullptr;
  TooltipState* t = r.ptr();
  Ref<Element*> trigger = t ? t->trigger : Ref<Element*>{};
  bool labelled = p.aria_label.len() > 0;
  Node* content = div(detail::merge(kTooltipContent, p.classes), children(),
                         labelled ? el(Tag::Span, "sr-only", p.aria_label)->role("tooltip")->attr("id", c.content_id)
                                  : nullptr,
                         overlay::AnchoredArrow({.classes = kTooltipArrow}))
                      ->ref(pr.ref)
                      ->data("slot", "tooltip-content")
                      ->data("state", detail::tooltip_state_name(pr.open, c.was_delayed))
                      ->on(EventType::PointerLeave, [r](Event& e) {
                        TooltipState* s = r.ptr();
                        if (s && s->hoverable && s->open) detail::tooltip_grace(s, e.pos, s->content.get(), s->trigger.get());
                      });
  if (!labelled) content->role("tooltip")->attr("id", c.content_id);
  overlay::AnchoredProps pp{.anchor = trigger,
                          .side = p.side,
                          .align = p.align,
                          .side_offset = p.side_offset,
                          .align_offset = p.align_offset,
                          .avoid_collisions = p.avoid_collisions,
                          .collision_padding = p.collision_padding,
                          .sticky_always = p.sticky_always,
                          .hide_when_detached = p.hide_when_detached,
                          .arrow_padding = p.arrow_padding,
                          .name = "tooltip"};
  return overlay::Portal({.open = pr.open}, overlay::layer_scope(layer, overlay::AnchoredContent(pp, content)));
}

}  // namespace detail

inline constexpr LibraryComponent<detail::TooltipProvider> TooltipProvider{};
inline constexpr LibraryComponent<detail::Tooltip> Tooltip{};
inline constexpr LibraryComponent<detail::TooltipTrigger> TooltipTrigger{};
inline constexpr LibraryComponent<detail::TooltipContent> TooltipContent{};

}  // namespace iw::ui::components
