#pragma once
// HoverCard (inkwell ui hover-card.tsx), with the behavior of the reference's HoverCard under it, on the
// overlay primitives (ui/overlay.h): a card previewing what a link leads to, for pointer users.
//   - The trigger (a link; asChild: an element child, a Button with variant link) opens the card
//     open_delay ms after the pointer enters it or it takes the focus (700 by default), and closes
//     it close_delay ms after the pointer leaves it or the focus does (300). The pointer entering
//     the card cancels the close (the delay is the grace to cross from the trigger to the card)
//     and leaving it closes it the same way; a press inside the card keeps it open until released.
//   - The content renders in a portal into the top layer, anchored to the trigger (side bottom,
//     align center, side_offset 4 by default) with data-side, data-align, data-state and the
//     --ui-hover-card-* variables. Escape and a press outside close it at once; the focus
//     moving does not. Exit animations through presence.
//
//   HoverCard({.open_delay = 10, .close_delay = 100},
//             HoverCardTrigger({}, Button({.variant = ButtonVariant::Link}, "Hover Here")),
//             HoverCardContent({.classes = "flex w-64 flex-col gap-0.5"}, ...));
//
// Difference: the reference takes the card's tabbable elements out of the tab order; here they stay in it
// (after the page: the card is portalled).
#include "ui/components/overlay_parts.h"

namespace iw::ui::components {

constexpr Str kHoverCardContent =
    "z-50 w-64 origin-(--ui-hover-card-content-transform-origin) rounded-none border border-border bg-popover p-3 text-xs "
    "text-popover-foreground shadow-md outline-hidden data-[side=bottom]:slide-in-from-top-2 "
    "data-[side=left]:slide-in-from-right-2 data-[side=right]:slide-in-from-left-2 data-[side=top]:slide-in-from-bottom-2 "
    "data-[state=closed]:animate-out data-[state=closed]:fade-out-0 data-[state=closed]:zoom-out-95 "
    "data-[state=open]:animate-in data-[state=open]:fade-in-0 data-[state=open]:zoom-in-95";

struct HoverCardProps {
  overlay::Controlled<bool> open;  // set: the parent owns the state (on_open_change asks)
  bool default_open = false;
  Fn<void(bool open)> on_open_change;
  f64 open_delay = 700;   // ms from the pointer entering (or the focus) to the card opening
  f64 close_delay = 300;  // ms from the pointer leaving (or the focus) to the card closing
};

// The only child when it is an element (asChild), else a link (an `a`) with these classes around
// the children.
struct HoverCardTriggerProps {
  Str classes;
};

struct HoverCardContentProps {
  Str classes;
  Side side = SideBottom;
  overlay::AnchoredAlign align = overlay::AnchoredAlign::Center;
  f32 side_offset = 4;
  f32 align_offset = 0;
  bool avoid_collisions = true;
  overlay::Insets collision_padding;
  bool sticky_always = false;
  bool hide_when_detached = false;
  // the reference's callbacks: prevent_default keeps the card open.
  Fn<void(Event&)> on_escape_key_down;
  Fn<void(Event&)> on_pointer_down_outside;
  Fn<void(Event&)> on_focus_outside;
  Fn<void(Event&)> on_interact_outside;
};

namespace detail {

struct HoverCardState {
  Ui* ui = nullptr;
  overlay::ControllableSetter<bool> set;
  Ref<Element*> trigger;
  f64 open_delay = 700, close_delay = 300;
  TimerId open_timer, close_timer;
  bool open = false;
  bool pointer_down_on_content = false;  // pressed inside the card: leaving it does not close it
};

struct HoverCardContext {
  Ref<HoverCardState> state;
  bool open = false;
  bool operator==(const HoverCardContext& o) const {
    return state.index == o.state.index && state.gen == o.state.gen && open == o.open;
  }
};
inline const Context<HoverCardContext> kHoverCardContext{};

inline void hover_card_clear(HoverCardState* s, TimerId* t) {
  if (t->index) s->ui->clear_timer(*t);
  *t = {};
}

// The pointer entered the trigger or the card, or the trigger took the focus.
inline void hover_card_open(Ref<HoverCardState> r) {
  HoverCardState* s = r.ptr();
  if (!s) return;
  hover_card_clear(s, &s->close_timer);
  hover_card_clear(s, &s->open_timer);
  if (s->open) return;
  s->open_timer = s->ui->set_timeout(
      [r] {
        if (HoverCardState* h = r.ptr()) {
          h->open_timer = {};
          auto set = h->set;
          set(true);
        }
      },
      s->open_delay);
}

// The pointer left the trigger or the card, or the focus left the trigger.
inline void hover_card_close(Ref<HoverCardState> r) {
  HoverCardState* s = r.ptr();
  if (!s) return;
  hover_card_clear(s, &s->open_timer);
  if (s->pointer_down_on_content) return;
  hover_card_clear(s, &s->close_timer);
  s->close_timer = s->ui->set_timeout(
      [r] {
        if (HoverCardState* h = r.ptr()) {
          h->close_timer = {};
          auto set = h->set;
          set(false);
        }
      },
      s->close_delay);
}

// <HoverCard>: its children hold a HoverCardTrigger and a HoverCardContent.
inline Node* HoverCard(const HoverCardProps& p) {
  Ref<HoverCardState> state = use_ref(HoverCardState{});
  overlay::Controllable<bool> open = overlay::use_controllable_state(p.open, p.default_open, p.on_open_change);
  Ref<Element*> trigger = use_ref<Element*>(nullptr);
  if (HoverCardState* s = state.ptr()) {
    s->ui = &current_ui();
    s->set = open.set;
    s->trigger = trigger;
    s->open_delay = p.open_delay;
    s->close_delay = p.close_delay;
    s->open = open.value;
  }
  use_effect([state] {
    return [state] {
      if (HoverCardState* s = state.ptr()) {
        detail::hover_card_clear(s, &s->open_timer);
        detail::hover_card_clear(s, &s->close_timer);
      }
    };
  });
  return provide(detail::kHoverCardContext, detail::HoverCardContext{state, open.value}, children());
}

inline Node* HoverCardTrigger(const HoverCardTriggerProps& p) {
  const detail::HoverCardContext& c = use_context(detail::kHoverCardContext);
  Ref<detail::HoverCardState> r = c.state;
  const Node* only = detail::only_element_child();
  Node* n = only ? clone(only) : el(Tag::A, p.classes, children());
  if (!detail::node_attr(n, "data-slot")) n->data("slot", "hover-card-trigger");
  if (detail::HoverCardState* s = r.ptr()) n->ref(s->trigger);
  return n->data("state", overlay::data_state(c.open))
      ->on(EventType::PointerEnter, [r](Event&) { detail::hover_card_open(r); })
      ->on(EventType::PointerLeave, [r](Event&) { detail::hover_card_close(r); })
      ->on(EventType::Focus, [r](Event&) { detail::hover_card_open(r); })
      ->on(EventType::Blur, [r](Event&) { detail::hover_card_close(r); });
}

// <HoverCardContent>: the card holding the children.
inline Node* HoverCardContent(const HoverCardContentProps& p) {
  struct Callbacks {
    Fn<void(Event&)> on_escape_key_down, on_pointer_down_outside, on_focus_outside, on_interact_outside;
  };
  const detail::HoverCardContext& c = use_context(detail::kHoverCardContext);
  Ref<HoverCardState> r = c.state;
  PresenceState pr = use_presence(c.open);
  Ref<Callbacks> on = use_ref(Callbacks{});
  if (Callbacks* cb = on.ptr())
    *cb = {p.on_escape_key_down, p.on_pointer_down_outside, p.on_focus_outside, p.on_interact_outside};
  overlay::Layer* layer = overlay::use_dismissable_layer(pr.ref,
                                                         {.open = pr.open,
                                                          .on_escape_key_down =
                                                              [on](Event& e) {
                                                                if (Callbacks* cb = on.ptr())
                                                                  detail::call_handler(cb->on_escape_key_down, e);
                                                              },
                                                          .on_pointer_down_outside =
                                                              [on](Event& e) {
                                                                if (Callbacks* cb = on.ptr())
                                                                  detail::call_handler(cb->on_pointer_down_outside, e);
                                                              },
                                                          .on_focus_outside =
                                                              [on](Event& e) {
                                                                if (Callbacks* cb = on.ptr())
                                                                  detail::call_handler(cb->on_focus_outside, e);
                                                                e.prevent_default();
                                                              },
                                                          .on_interact_outside =
                                                              [on](Event& e) {
                                                                if (Callbacks* cb = on.ptr())
                                                                  detail::call_handler(cb->on_interact_outside, e);
                                                              },
                                                          .on_dismiss =
                                                              [r] {
                                                                if (HoverCardState* s = r.ptr()) {
                                                                  detail::hover_card_clear(s, &s->open_timer);
                                                                  detail::hover_card_clear(s, &s->close_timer);
                                                                  auto set = s->set;
                                                                  set(false);
                                                                }
                                                              }});
  // A press inside the card keeps it open until the button is released, wherever.
  Document* doc = document();
  bool mounted = pr.mounted;
  use_effect(
      [doc, r, mounted]() -> Fn<void()> {
        if (!mounted) return nullptr;
        u32 up = add_document_listener(
            doc, EventType::PointerUp,
            [r](Event&) {
              if (HoverCardState* s = r.ptr()) s->pointer_down_on_content = false;
            },
            true);
        return [doc, r, up] {
          remove_document_listener(doc, up);
          if (HoverCardState* s = r.ptr()) s->pointer_down_on_content = false;
        };
      },
      mounted);
  if (!pr.mounted) return nullptr;
  HoverCardState* s = r.ptr();
  Node* content = div(detail::merge(kHoverCardContent, p.classes), children())
                      ->ref(pr.ref)
                      ->data("slot", "hover-card-content")
                      ->data("state", overlay::data_state(pr.open))
                      ->on(EventType::PointerEnter, [r](Event&) { detail::hover_card_open(r); })
                      ->on(EventType::PointerLeave, [r](Event&) { detail::hover_card_close(r); })
                      ->on(EventType::PointerDown, [r](Event&) {
                        if (HoverCardState* h = r.ptr()) h->pointer_down_on_content = true;
                      });
  overlay::AnchoredProps pp{.anchor = s ? s->trigger : Ref<Element*>{},
                          .side = p.side,
                          .align = p.align,
                          .side_offset = p.side_offset,
                          .align_offset = p.align_offset,
                          .avoid_collisions = p.avoid_collisions,
                          .collision_padding = p.collision_padding,
                          .sticky_always = p.sticky_always,
                          .hide_when_detached = p.hide_when_detached,
                          .name = "hover-card"};
  return overlay::Portal({.open = pr.open}, overlay::layer_scope(layer, overlay::AnchoredContent(pp, content)));
}

}  // namespace detail

inline constexpr LibraryComponent<detail::HoverCard> HoverCard{};
inline constexpr LibraryComponent<detail::HoverCardTrigger> HoverCardTrigger{};
inline constexpr LibraryComponent<detail::HoverCardContent> HoverCardContent{};

}  // namespace iw::ui::components
