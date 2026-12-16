#pragma once
// Popover (inkwell ui popover.tsx), with the behavior of the reference's Popover under it, on the overlay
// primitives (ui/overlay.h):
//   - Popover holds the open state, its own (default_open) or the parent's (open, with
//     on_open_change), and renders no element.
//   - PopoverTrigger toggles it (aria-haspopup="dialog", aria-expanded, aria-controls, data-state);
//     as in the reference's asChild, an element child (a Button) becomes the trigger.
//   - PopoverContent renders in a portal into the top layer, anchored to the trigger (or to a
//     PopoverAnchor) by the reference's Anchored: side and align (bottom, center by default), side_offset 4,
//     collisions with the window (flip, shift), data-side and data-align on the content, and the
//     --ui-popover-* variables the registry's classes read (transform origin, available size, trigger
//     size). It is a dismissable layer (role="dialog") with a focus scope: the focus moves inside
//     when it opens (to the first tabbable, else the content), Tab cycles inside, and it returns to
//     the trigger when it closes, unless the user pressed elsewhere. Escape, a press or the focus
//     outside close it; a press on the trigger toggles it instead. Not modal by default: the page
//     stays live. Modal (PopoverProps::modal): the page is inert while it is open and the focus is
//     trapped (a secondary press outside still closes it, leaving the focus where it is).
//   - Exit animations: the content stays mounted with data-state="closed" until its animate-out
//     classes end (presence, ui/anim.h).
//
//   Popover({},
//           PopoverTrigger({}, Button({.variant = ButtonVariant::Outline}, "Open popover")),
//           PopoverContent({.classes = "w-80"}, ...));
#include "ui/components/button.h"
#include "ui/components/overlay_parts.h"

namespace iw::ui::components {

constexpr Str kPopoverContent =
    "z-50 w-72 origin-(--ui-popover-content-transform-origin) rounded-md border border-border bg-popover p-4 text-sm "
    "text-popover-foreground shadow-md outline-hidden data-[side=bottom]:slide-in-from-top-2 "
    "data-[side=left]:slide-in-from-right-2 data-[side=right]:slide-in-from-left-2 data-[side=top]:slide-in-from-bottom-2 "
    "data-[state=closed]:animate-out data-[state=closed]:fade-out-0 data-[state=closed]:zoom-out-95 "
    "data-[state=open]:animate-in data-[state=open]:fade-in-0 data-[state=open]:zoom-in-95";
constexpr Str kPopoverHeader = "flex flex-col gap-0.5 text-xs";
constexpr Str kPopoverTitle = "text-sm font-medium";
constexpr Str kPopoverDescription = "text-xs text-muted-foreground";

struct PopoverProps {
  overlay::Controlled<bool> open;  // set: the parent owns the state (the parts call on_open_change only)
  bool default_open = false;
  Fn<void(bool open)> on_open_change;
  bool modal = false;  // the page inert and the focus trapped while it is open
};

// PopoverTrigger, PopoverAnchor, PopoverClose: the only child when it is an element (asChild),
// else a button (an anchor: a div) with these classes around the children. PopoverHeader,
// PopoverTitle, PopoverDescription: these classes merged last.
struct PopoverPartProps {
  Str classes;
};

struct PopoverContentProps {
  Str classes;
  Side side = SideBottom;
  overlay::AnchoredAlign align = overlay::AnchoredAlign::Center;
  f32 side_offset = 4;
  f32 align_offset = 0;
  bool avoid_collisions = true;
  overlay::Insets collision_padding;
  bool sticky_always = false;      // shifts into view even past the trigger (the reference sticky="always")
  bool hide_when_detached = false;  // hidden while the trigger is scrolled out of view
  // the reference's callbacks: prevent_default skips what they come before (the focus moving in on open
  // and back to the trigger on close; the popover closing).
  Fn<void(Event&)> on_open_auto_focus;
  Fn<void(Event&)> on_close_auto_focus;
  Fn<void(Event&)> on_escape_key_down;
  Fn<void(Event&)> on_pointer_down_outside;
  Fn<void(Event&)> on_focus_outside;
  Fn<void(Event&)> on_interact_outside;
};

namespace detail {

struct PopoverContext {
  overlay::ControllableSetter<bool> set;
  Ref<Element*> trigger;
  Ref<Element*> anchor;  // PopoverAnchor's element
  StateHandle<bool> custom_anchor;  // a PopoverAnchor is mounted: the content is placed against it
  Str content_id;
  bool open = false;
  bool modal = false;
  bool has_anchor = false;  // custom_anchor's value in this render
  bool operator==(const PopoverContext& o) const {
    return set.own.index == o.set.own.index && set.own.gen == o.set.own.gen && trigger.index == o.trigger.index &&
           content_id == o.content_id && open == o.open && modal == o.modal && has_anchor == o.has_anchor;
  }
};
inline const Context<PopoverContext> kPopoverContext{};

struct PopoverCallbacks {
  Fn<void(Event&)> on_open_auto_focus, on_close_auto_focus, on_escape_key_down, on_pointer_down_outside,
      on_focus_outside, on_interact_outside;
};

// What the content remembers between its open and its close (the reference's refs).
struct PopoverFlags {
  bool outside = false;          // not modal: a press or the focus went outside
  bool pointer_outside = false;  // ... a press did (a focus moving out after it is its own)
  bool secondary = false;        // modal: closed by a secondary press outside
};

// <Popover>: its children hold a PopoverTrigger and a PopoverContent (and maybe a PopoverAnchor).
inline Node* Popover(const PopoverProps& p) {
  overlay::Controllable<bool> state = overlay::use_controllable_state(p.open, p.default_open, p.on_open_change);
  detail::PopoverContext c;
  c.set = state.set;
  c.trigger = use_ref<Element*>(nullptr);
  c.anchor = use_ref<Element*>(nullptr);
  c.custom_anchor = use_state(false);
  c.content_id = use_id();
  c.open = state.value;
  c.modal = p.modal;
  c.has_anchor = c.custom_anchor.get();
  return provide(detail::kPopoverContext, c, children());
}

inline Node* PopoverTrigger(const PopoverPartProps& p) {
  const detail::PopoverContext& c = use_context(detail::kPopoverContext);
  overlay::ControllableSetter<bool> set = c.set;
  bool next = !c.open;
  return detail::trigger_node(p.classes, "popover-trigger")
      ->ref(c.trigger)
      ->aria("haspopup", "dialog")
      ->aria("expanded", c.open ? Str("true") : Str("false"))
      ->aria("controls", c.content_id)
      ->data("state", overlay::data_state(c.open))
      ->on(EventType::Click, [set, next](Event& e) {
        if (!e.prevented) set(next);
      });
}

// <PopoverAnchor>: what the content is placed against instead of the trigger.
inline Node* PopoverAnchor(const PopoverPartProps& p) {
  const detail::PopoverContext& c = use_context(detail::kPopoverContext);
  StateHandle<bool> flag = c.custom_anchor;
  use_layout_effect([flag]() -> Fn<void()> {
    flag.set(true);
    return [flag] { flag.set(false); };
  });
  const Node* only = detail::only_element_child();
  Node* n = only ? clone(only) : div(p.classes, children());
  if (!detail::node_attr(n, "data-slot")) n->data("slot", "popover-anchor");
  return n->ref(c.anchor);
}

inline Node* PopoverClose(const PopoverPartProps& p) {
  const detail::PopoverContext& c = use_context(detail::kPopoverContext);
  overlay::ControllableSetter<bool> set = c.set;
  return detail::trigger_node(p.classes, "popover-close")->on(EventType::Click, [set](Event& e) {
    if (!e.prevented) set(false);
  });
}

// <PopoverContent>: the anchored box holding the children.
inline Node* PopoverContent(const PopoverContentProps& p) {
  const detail::PopoverContext& c = use_context(detail::kPopoverContext);
  bool modal = c.modal;
  PresenceState pr = use_presence(c.open);
  Ref<PopoverCallbacks> on = use_ref(PopoverCallbacks{});
  if (PopoverCallbacks* cb = on.ptr())
    *cb = {p.on_open_auto_focus, p.on_close_auto_focus, p.on_escape_key_down, p.on_pointer_down_outside,
           p.on_focus_outside, p.on_interact_outside};
  Ref<PopoverFlags> flags = use_ref(PopoverFlags{});
  Ref<Element*> trigger = c.trigger;
  overlay::ControllableSetter<bool> set = c.set;
  overlay::Layer* layer = overlay::use_dismissable_layer(
      pr.ref,
      {.open = pr.open,
       .modal = modal,
       .on_escape_key_down =
           [on](Event& e) {
             if (PopoverCallbacks* cb = on.ptr()) detail::call_handler(cb->on_escape_key_down, e);
           },
       .on_pointer_down_outside =
           [on, flags, modal](Event& e) {
             if (PopoverCallbacks* cb = on.ptr()) detail::call_handler(cb->on_pointer_down_outside, e);
             if (PopoverFlags* f = flags.ptr(); f && modal) f->secondary = detail::secondary_press(e);
           },
       .on_focus_outside =
           [on, modal](Event& e) {
             if (PopoverCallbacks* cb = on.ptr()) detail::call_handler(cb->on_focus_outside, e);
             if (modal) e.prevent_default();  // the focus scope keeps it inside
           },
       .on_interact_outside =
           [on, flags, trigger, modal](Event& e) {
             if (PopoverCallbacks* cb = on.ptr()) detail::call_handler(cb->on_interact_outside, e);
             if (modal) return;
             PopoverFlags* f = flags.ptr();
             if (f && !e.prevented) {
               f->outside = true;
               if (e.type == EventType::PointerDown) f->pointer_outside = true;
             }
             if (detail::overlay_within(trigger.get(), e.target)) e.prevent_default();  // the trigger toggles it
             // The focus moving out after a press outside is that press's: it decided already.
             if (f && e.type == EventType::FocusIn && f->pointer_outside) e.prevent_default();
           },
       .on_dismiss = [set] { set(false); }});
  overlay::use_focus_scope(pr.ref,
                           {.active = pr.open,
                            .trapped = modal,
                            .loop = true,
                            .return_focus = c.trigger,
                            .on_mount_auto_focus =
                                [on](Event& e) {
                                  if (PopoverCallbacks* cb = on.ptr()) detail::call_handler(cb->on_open_auto_focus, e);
                                },
                            .on_unmount_auto_focus =
                                [on, flags, modal](Event& e) {
                                  if (PopoverCallbacks* cb = on.ptr()) detail::call_handler(cb->on_close_auto_focus, e);
                                  PopoverFlags* f = flags.ptr();
                                  if (!f) return;
                                  // The focus stays where the user put it: elsewhere (not modal), or
                                  // where a secondary press outside opens a context menu (modal).
                                  if (!e.prevented && (modal ? f->secondary : f->outside)) e.prevent_default();
                                  *f = PopoverFlags{};
                                }});
  if (!pr.mounted) return nullptr;
  Node* content = div(detail::merge(kPopoverContent, p.classes), children())
                      ->ref(pr.ref)
                      ->tab_index(-1)
                      ->role("dialog")
                      ->attr("id", c.content_id)
                      ->data("slot", "popover-content")
                      ->data("state", overlay::data_state(pr.open));
  overlay::AnchoredProps pp{.anchor = c.has_anchor ? c.anchor : c.trigger,
                          .side = p.side,
                          .align = p.align,
                          .side_offset = p.side_offset,
                          .align_offset = p.align_offset,
                          .avoid_collisions = p.avoid_collisions,
                          .collision_padding = p.collision_padding,
                          .sticky_always = p.sticky_always,
                          .hide_when_detached = p.hide_when_detached,
                          .name = "popover"};
  return overlay::Portal({.open = pr.open}, overlay::layer_scope(layer, overlay::AnchoredContent(pp, content)));
}

}  // namespace detail

inline constexpr LibraryComponent<detail::Popover> Popover{};
inline constexpr LibraryComponent<detail::PopoverTrigger> PopoverTrigger{};
inline constexpr LibraryComponent<detail::PopoverAnchor> PopoverAnchor{};
inline constexpr LibraryComponent<detail::PopoverClose> PopoverClose{};
inline constexpr LibraryComponent<detail::PopoverContent> PopoverContent{};

template<typename... C> Node* PopoverHeader(const PopoverPartProps& p, C&&... children) {
  return div(detail::merge(kPopoverHeader, p.classes), forward<C>(children)...)->data("slot", "popover-header");
}
template<typename... C> Node* PopoverTitle(const PopoverPartProps& p, C&&... children) {
  return div(detail::merge(kPopoverTitle, p.classes), forward<C>(children)...)->data("slot", "popover-title");
}
template<typename... C> Node* PopoverDescription(const PopoverPartProps& p, C&&... children) {
  return el(Tag::P, detail::merge(kPopoverDescription, p.classes), forward<C>(children)...)
      ->data("slot", "popover-description");
}

}  // namespace iw::ui::components
