#pragma once
// Overlay primitives: portals, anchor positioning, dismissal, focus scopes and open state. Dialog,
// AlertDialog, Sheet, Drawer, Popover, Tooltip, HoverCard, DropdownMenu, ContextMenu, Menubar,
// Select, Combobox, NavigationMenu and toasts are built from them.
//
// - Top layer (Portal): content renders through a portal into the tree's overlay root
//   (Ui::overlay_root), a stacking context above everything the page paints. Each Portal is a layer
//   of its own (a stacking context); layers stack in the order they opened (a dialog opened from a
//   popover sits above it), and tier 1 layers (toasts) stay above every tier 0 layer.
// - Modal layers (LayerOptions::modal, the Modal helper): while one is open, what paints below its
//   layer is inert (Document::modal, is_inert in ui/events.h): no pointer events, no focus, not in
//   the tab order, and its scroll containers ignore the wheel (the scroll lock), while the modal
//   layer, the layers opened after it and the higher tiers (toasts) stay interactive. Modal renders
//   a backdrop element (the component's DialogOverlay, bg-black/50) under the content.
// - Anchored positioning (AnchoredContent, AnchoredArrow; compute_placement is the math):
//   side, alignment, side and alignment offsets, collisions with the
//   viewport (or a boundary element) and padding: flip to the other side, shift along it (sticky
//   partial or always), the arrow (centered on the anchor, hidden when it cannot point at it), the
//   CSS variables inkwell ui reads on the content (--ui-<name>-content-transform-origin,
//   -content-available-width / -height, --ui-<name>-trigger-width / -height) and data-side /
//   data-align on it, virtual anchors (a rect: a context menu's pointer) and hiding the content
//   when the anchor is clipped away (hide_when_detached).
// - Dismissal (use_dismissable_layer): Escape (the topmost layer only), a press outside, the focus
//   moving outside, with callbacks that can prevent it (on_escape_key_down, on_pointer_down_outside,
//   on_focus_outside, on_interact_outside). Layers opened from inside another one (rendered under
//   its layer_scope) are its children: a press in a child, or the focus moving into it, is not
//   outside its parent. The component tree decides that, like React's (context_at in ui/tree.h),
//   so it holds before the child's layer registers (its content focusing itself as it mounts) and
//   while it animates out. Layers below a modal layer hear no press outside (they are inert).
//   Branches (use_dismissable_branch: a toast viewport) are inside every layer.
// - Focus (use_focus_scope): initial focus (an element, else the first tabbable, else the
//   container), Tab and Shift+Tab cycling inside (loop) or stopping at the edges (trapped), the
//   focus kept inside a trapped scope (pulled back when it leaves, kept when a press lands outside,
//   on a backdrop), and returned on close to what had it before (the trigger), unless the user moved
//   it elsewhere meanwhile. Portalled content that neither loops nor traps gets focus guards: it
//   tabs as if it came right after its trigger (FocusScopeOptions::anchor).
//   To preserve keyboard focus visibility when moving focus yourself, use
//   ui::focus(doc, target, ui::last_input_keyboard(doc)) from ui/events.h.
// - State: use_controllable_state (the reference useControllableState: controlled or uncontrolled open
//   state) and data_state (data-state="open" / "closed").
//
//   // A popover: trigger, content in a layer, anchored below the trigger.
//   Node* PopoverDemo() {
//     auto open = use_state(false);
//     Ref<Element*> trigger = use_ref<Element*>(nullptr), content = use_ref<Element*>(nullptr);
//     overlay::Layer* layer = overlay::use_dismissable_layer(
//         content, {.open = open.get(), .on_dismiss = [open] { open.set(false); }});
//     overlay::use_focus_scope(content, {.active = open.get(), .loop = true});
//     return fragment(
//         Button({.on_click = [open] { open.set(!open.get()); }}, "Open")->ref(trigger),
//         open.get() ? overlay::Portal({}, overlay::layer_scope(layer,
//                          overlay::AnchoredContent({.anchor = trigger, .side_offset = 4, .name = "popover"},
//                                                   div(kPopoverContent, "...")->ref(content)->tab_index(-1)
//                                                       ->data("state", overlay::data_state(open.get())))))
//                    : nullptr);
//   }
//
// Exit animations (the animation module's presence, ui/anim.h): the primitives take an `open` flag,
// and closed content may stay mounted while its exit animation runs. Closed, a layer is not
// dismissable or modal anymore (the page is interactive again at once), its focus scope has
// returned the focus, the Portal's layer lets the pointer through (data-state=closed), and anchored
// content keeps following its anchor. Render while the presence says mounted, pass its open state
// to the primitives and its ref as the content's (the element whose animations it waits for):
//   PresenceState pr = use_presence(open.get());  // mounted until the exit animation ends
//   overlay::Layer* layer = overlay::use_dismissable_layer(pr.ref, {.open = pr.open, ...});
//   overlay::use_focus_scope(pr.ref, {.active = pr.open, .loop = true});
//   return pr.mounted ? overlay::Portal({.open = pr.open}, overlay::layer_scope(layer,
//              overlay::AnchoredContent({...}, div(kPopoverContent, ...)->ref(pr.ref)
//                  ->data("state", overlay::data_state(pr.open))))) : nullptr;
// A modal's backdrop animates out on its own (the component's DialogOverlay fades out faster than the
// content zooms out): give it a presence of its own through ModalProps::backdrop_ref, and drop its
// classes once it is unmounted (ModalProps::backdrop empty: no backdrop).
//
// Performance: positioning runs in overlays_frame (after the layout effects of every frame pass,
// see ui/runtime.h) for the mounted anchored content only, and only where something moved: the
// paint dirty bits on the way up from the anchor and the content (a rect, a scroll offset, a
// transform changed this frame) and the viewport decide whether to measure (O(depth)); then the
// anchor's window box, the content's size and the boundary are compared with the last ones and
// nothing is computed when they are unchanged. A new position is Element::offset (paint only: no
// render, restyle or relayout); content anchored inside other anchored content follows it in the
// same frame. The content renders again only when what it shows changes (data-side after a flip,
// the arrow hidden, the CSS variables it reads). Variables nothing reads are not published, so a
// tooltip following its trigger through a scroll costs one paint-only placement per frame and
// allocates nothing. Dismissal and focus listen through the document listeners (ui/events.h); the
// inert check is O(depth). overlay_stats counts what the module holds and the placements it made.
//
// One UI thread. Records live in the hooks of the components that call them.
#include "ui/events.h"
#include "ui/tree.h"

namespace iw::ui {

// The reading direction a subtree's components share (components::DirectionProvider): 0 without a
// provider, else 1 + Direction. AnchoredContent gives it to its top layer wrapper, which does not
// inherit the direction of its trigger.
inline const Context<u8> kDirectionContext{0};
inline Str direction_name(Direction d) {
  return d == Direction::Rtl ? Str("rtl") : d == Direction::Auto ? Str("auto") : Str("ltr");
}

namespace overlay_detail {
// Index in the enabled collection. -2 means the key is not a movement, -1 means no item.
inline i32 menu_destination(platform::Key key, i32 cur, i32 n, bool horizontal, bool loop, bool rtl = false) {
  using platform::Key;
  Key fwd = horizontal ? (rtl ? Key::Left : Key::Right) : Key::Down;
  Key back = horizontal ? (rtl ? Key::Right : Key::Left) : Key::Up;
  if (key == fwd) return !n ? -1 : cur + 1 < n ? cur + 1 : loop ? 0 : cur;
  if (key == back) return cur > 0 ? cur - 1 : cur < 0 || loop ? n - 1 : cur;
  if (key == Key::Home || key == Key::PageUp) return n ? 0 : -1;
  if (key == Key::End || key == Key::PageDown) return n - 1;
  return -2;
}
}  // namespace overlay_detail

namespace overlay {

// ---------------------------------------------------------------------------------------------
// State

// the default data-state values.
inline Str data_state(bool open) { return open ? Str("open") : Str("closed"); }

// A prop the parent may control: unset (the default), the component owns the value. Set, the
// component shows it and asks through its on_..._change callback. A Controlled<Str> takes a literal,
// a Str or a String. The component copies a String when it is called, so a local String is fine; a
// temporary String is refused: `.value = "b"`, `.value = name`.
// The copy: a props type holding a Controlled<Str> defines `void own() { value.own(); }`,
// which component calls on its copy of the props (debug reports a component whose props miss it).
template<typename T> struct Controlled {
  T value{};
  bool set = false;
#if IW_DEBUG
  bool borrowed = false;  // views a caller's String until own() copies it (not compared)
  // Where the value was given: a component that cannot take changes reports it (check_fixed_value,
  // not compared).
  Site site{nullptr, 0, 0};
#endif
  constexpr Controlled() = default;
  constexpr Controlled(T v, [[maybe_unused]] Site at = Site()) : value(v), set(true) {
#if IW_DEBUG
    site = at;
#endif
  }
  template<usize N>
  consteval Controlled(const char (&lit)[N], [[maybe_unused]] Site at = Site())
    requires is_same<T, Str>
      : value(lit), set(true) {
#if IW_DEBUG
    site = at;
#endif
  }
  Controlled(const String& s, [[maybe_unused]] Site at = Site())
    requires is_same<T, Str>
      : value(s.str()), set(true) {
#if IW_DEBUG
    borrowed = true;
    site = at;
#endif
  }
  // Copies a set value into ui's render region, where the props copy lives.
  void own()
    requires is_same<T, Str>
  {
    if (set) value = str(value);
#if IW_DEBUG
    borrowed = false;
#endif
  }
  // A temporary String, const or not, is an error at the caller's line in both forms: the aggregate
  // `RadioGroupProps p{.value = make()};` would dangle before any call could copy it. A deleted
  // constructor only makes a call's braced props not viable ("no matching function").
  template<typename S>
    requires is_same<T, Str> && (is_same<S, String> || is_same<S, const String>)
  Controlled(S&&) __attribute__((diagnose_if(true,
                                             "a temporary String cannot be a controlled value: name it first "
                                             "(String v = ...; .value = v) or pass str(s.str())",
                                             "error"))) {}
  bool operator==(const Controlled& o) const { return set == o.set && (!set || detail::values_equal(value, o.value)); }
};

template<typename T> struct ControllableSlot {
  Controlled<T> prop;  // the parent's value, when it controls it
  Fn<void(T)> on_change;
};

// Changes a controllable value (trivially copyable: capture it in callbacks). Controlled, it asks
// the parent through on_change (when the value differs); uncontrolled, it stores the value and
// tells on_change.
template<typename T> struct ControllableSetter {
  StateHandle<T> own;
  Ref<ControllableSlot<T>> slot;
  // The value now: the parent's, else the stored one (a change stores it before the next render).
  T current() const {
    ControllableSlot<T>* s = slot.ptr();
    if (!s) return T{};
    return s->prop.set ? s->prop.value : own.get();
  }
  void operator()(T v) const {
    ControllableSlot<T>* s = slot.ptr();
    if (!s) return;
    if (detail::values_equal(v, current())) return;
    // The listener's captures must outlive a synchronous unmount inside it.
    auto notify = s->on_change;
    if (!s->prop.set) own.set(v);
    if (notify) notify(v);
  }
};

template<typename T> struct Controllable {
  T value;
  ControllableSetter<T> set;
};

// the default useControllableState: the value is the prop when the parent controls it, else the
// component's own state starting at default_value.
//   auto open = overlay::use_controllable_state(p.open, p.default_open, p.on_open_change);
//   ...->on_click([set = open.set, v = open.value] { set(!v); });
template<typename T>
Controllable<T> use_controllable_state(Controlled<T> prop, T default_value, Fn<void(T)> on_change = nullptr,
                                       Site site = Site()) {
  HookScope scope(site);
  StateHandle<T> own = use_state(default_value);
  Ref<ControllableSlot<T>> slot = use_ref(ControllableSlot<T>{});
  if (ControllableSlot<T>* s = slot.ptr()) {
    s->prop = prop;
    s->on_change = on_change;
  }
  return {prop.set ? prop.value : own.get(), ControllableSetter<T>{own, slot}};
}

// Str values: the component keeps its own copy in a String (updated in place), so the default and
// the values given to the setter may be transient. on_change's argument is valid during the call.
template<> struct ControllableSetter<Str> {
  StateHandle<String> own;
  Ref<ControllableSlot<Str>> slot;
  // The value now (valid until the next change or render).
  Str current() const {
    ControllableSlot<Str>* s = slot.ptr();
    if (!s) return {};
    return s->prop.set ? s->prop.value : own.get().str();
  }
  void operator()(Str v) const {
    ControllableSlot<Str>* s = slot.ptr();
    if (!s) return;
    if (v == current()) return;
    auto notify = s->on_change;
    // A copy: v may point into the stored value, and the listener may render at once and unmount
    // this component (and the caller's strings with it).
    ArenaScope scope(scratch());
    char* copy = arena_array<char>(scratch(), v.len() + 1);
    if (v.len()) memcpy(copy, v.ptr, v.len());
    v = Str(copy, v.len());
    if (!s->prop.set) own.update([v](String& o) {
      o.clear();
      o.append(v);
    });
    if (notify) notify(v);
  }
};

// The value returned is a copy in the render region (valid until the component renders again).
inline Controllable<Str> use_controllable_state(Controlled<Str> prop, Str default_value,
                                                Fn<void(Str)> on_change = nullptr, Site site = Site()) {
#if IW_DEBUG
  if (prop.borrowed) detail::report_borrowed_controlled(current_ui(), prop.value.ptr);
#endif
  HookScope scope(site);
  StateHandle<String> own = use_state_with([&] { return String(default_value); });
  Ref<ControllableSlot<Str>> slot = use_ref(ControllableSlot<Str>{});
  Str value = str(prop.set ? prop.value : own.get().str());
  if (ControllableSlot<Str>* s = slot.ptr()) {
    s->prop = prop.set ? Controlled<Str>(value) : Controlled<Str>{};
    s->on_change = on_change;
  }
  return {value, ControllableSetter<Str>{own, slot}};
}

// ---------------------------------------------------------------------------------------------
// Top layer

constexpr Str kLayerClasses = "relative z-0 data-[state=closed]:pointer-events-none";
constexpr Str kLayerTopClasses = "relative z-10 data-[state=closed]:pointer-events-none";

struct PortalProps {
  bool open = true;  // data-state on the layer; closed (an exit animation), it lets the pointer through
  u8 tier = 0;       // 0: dialogs, popovers, menus, tooltips; 1: above every tier 0 layer (toasts)
  Str slot;          // data-slot of the layer element ("dialog-portal"); empty: "portal"
};

// Renders children in a new layer of the top layer: an element in a portal (Ui::portal) that is a
// stacking context of its own, above the layers opened before it. It has no height: what it holds
// positions itself (fixed, like the component's dialog and the default anchored wrapper). An element helper
// rendered inline (no component instance).
template<typename... C> Node* Portal(const PortalProps& p, C&&... children) {
  return portal(div(p.tier ? kLayerTopClasses : kLayerClasses, forward<C>(children)...)
                       ->attr("data-overlay-layer", Str())
                       ->data("slot", p.slot.len() ? p.slot : Str("portal"))
                       ->data("state", data_state(p.open)));
}

// ---------------------------------------------------------------------------------------------
// Dismissable layers

struct LayerOptions {
  bool open = true;   // dismissable (and modal) while open; closed, it is closing (an exit animation)
  bool modal = false; // what lies below its layer is inert while it is open
  // The KeyDown of an Escape that would dismiss the layer (only the topmost layer hears it):
  // prevent_default keeps it open.
  Fn<void(Event&)> on_escape_key_down;
  // The PointerDown of a press outside (target null: on nothing), then on_interact_outside:
  // prevent_default keeps the layer open. Layers below a modal layer hear none.
  Fn<void(Event&)> on_pointer_down_outside;
  // The FocusIn of the focus moving outside, then on_interact_outside.
  Fn<void(Event&)> on_focus_outside;
  Fn<void(Event&)> on_interact_outside;
  // The layer should close (once per frame).
  Fn<void()> on_dismiss;
};

struct Layer;  // a dismissable layer's record (overlay.cpp)

// The layer a component renders inside (null: none), for nested layers.
inline const Context<Layer*> kLayerContext{nullptr};

// Makes the element el refers to (the content: its node has ->ref(el)) a dismissable layer while
// o.open: Escape, a press outside it or the focus moving outside it call o.on_dismiss. It is
// inside the layer the caller renders in (kLayerContext): render its content under
// layer_scope(the result, ...) so layers opened from it are its children. Registers in a layout
// effect (the element exists then) and unregisters when closed or unmounted.
Layer* use_dismissable_layer(Ref<Element*> el, const LayerOptions& o, Site site = Site());

// Renders children inside layer: dismissable layers and focus scopes created below are its
// children (a press inside a child layer is inside this one).
template<typename... C> Node* layer_scope(Layer* layer, C&&... children) {
  return provide(kLayerContext, layer, forward<C>(children)...);
}

// An element whose subtree is inside every dismissable layer (the reference DismissableLayer.Branch: a
// toast viewport, so pressing a toast dismisses no popover).
void use_dismissable_branch(Ref<Element*> el, Site site = Site());

// ---------------------------------------------------------------------------------------------
// Focus scopes

struct FocusScopeOptions {
  bool active = true;   // focus managed while active (open); deactivating returns the focus
  bool trapped = false; // the focus stays inside: Tab stops at the edges, focus moving out comes back
  bool loop = false;    // Tab past the last tabbable goes to the first (Shift+Tab: back to the last)
  Ref<Element*> initial_focus;  // focused on activation (else the first tabbable, else the container)
  // Where the focus returns on deactivation (DropdownMenu and Select: their trigger, which a press
  // that opened them did not focus); empty: what had it on activation.
  Ref<Element*> return_focus;
  // The focus guards of portalled content that neither loops nor traps: the element
  // it belongs after in the tab order, its trigger. Tab on the anchor moves into the content,
  // Shift+Tab from the content's first tabbable back to the anchor, and Tab past its last tabbable to
  // what follows the anchor (the content tabs as if it came right after its trigger, not at the end
  // of the document where its portal is).
  Ref<Element*> anchor;
  // On activation, before the initial focus moves (Event::target: the container): prevent_default
  // keeps the focus where it is.
  Fn<void(Event&)> on_mount_auto_focus;
  // On deactivation (Event::target: the container, null once it is gone): prevent_default keeps the
  // focus where it is instead of returning it. Runs while the content unmounts: set state or
  // prevent, do not move the focus from it.
  Fn<void(Event&)> on_unmount_auto_focus;
};

// Manages the focus of a container (its node has ->ref(container); give it ->tab_index(-1) so it
// can hold the focus itself when nothing inside can). The newest active scope is the one that
// traps; deactivating it gives that role back to the previous one (the default focus scope stack).
void use_focus_scope(Ref<Element*> container, const FocusScopeOptions& o, Site site = Site());

// The tabbable elements of root's subtree in tree order (first and last; null when none), skipping
// what is not rendered.
void tabbable_edges(Element* root, Element** first, Element** last);

// ---------------------------------------------------------------------------------------------
// Modal layers

struct ModalProps {
  bool open = true;
  Str backdrop;             // the backdrop's classes (the component's DialogOverlay); empty: none
  Str backdrop_slot = "overlay";  // its data-slot ("dialog-overlay", "sheet-overlay")
  Ref<Element*> backdrop_ref;     // its ref (the presence of its own exit animation)
  PortalProps portal;       // its open flag follows `open`
  LayerOptions layer;       // .modal and .open are set
  FocusScopeOptions focus;  // .trapped, .loop and .active are set
};

// A modal layer (Dialog, AlertDialog, Sheet, Drawer), a component: overlay::Modal({...},
// content). A Portal with the backdrop (data-state, data-slot) under the content, children[0]: the
// content element node (the dialog box; another kind of node is wrapped in a div), given data-state.
// It becomes a modal dismissable layer with a trapped, looping focus scope (its ref is used, or set
// when it has none), rendered under its layer_scope.
namespace detail { Node* Modal(const ModalProps& p); }
inline constexpr LibraryComponent<detail::Modal> Modal{};

// ---------------------------------------------------------------------------------------------
// Anchored positioning

enum class AnchoredAlign : u8 { Start, Center, End };

Str side_name(Side s);              // "top", "right", "bottom", "left" (data-side)
Str align_name(AnchoredAlign a);      // "start", "center", "end" (data-align)

// Padding per side (collision padding). A number pads every side.
struct Insets {
  f32 top = 0, right = 0, bottom = 0, left = 0;
  constexpr Insets() = default;
  constexpr Insets(f32 all) : top(all), right(all), bottom(all), left(all) {}
  constexpr Insets(f32 t, f32 r, f32 b, f32 l) : top(t), right(r), bottom(b), left(l) {}
  bool operator==(const Insets&) const = default;
};

// What compute_placement places: window logical px.
struct PlacementInput {
  Rect anchor;               // the anchor's border box
  Rect anchor_clip = {-1e7f, -1e7f, 1e7f, 1e7f};  // what clips the anchor (its scroll containers)
  V2 floating;               // the content's size
  Rect boundary;             // the collision boundary (the viewport, or a boundary element within it)
  Side side = SideBottom;
  AnchoredAlign align = AnchoredAlign::Center;
  f32 side_offset = 0;
  f32 align_offset = 0;      // along the side, away from the aligned edge (start and end only)
  bool avoid_collisions = true;
  Insets padding;            // collision padding
  bool sticky_always = false;  // shift the content into view even past the anchor (the reference sticky="always")
  bool hide_when_detached = false;
  bool arrow = false;        // an arrow element exists
  V2 arrow_size;             // its size (layout box, unrotated)
  V2 arrow_client;           // the padding box size of its containing block (0: the content's size)
  f32 arrow_padding = 0;
  f32 dpr = 1;               // positions round to device pixels
  // Right to left content: the start of the top and bottom sides is their
  // right end, and the align offset moves left from it. Placement::align stays as given.
  bool rtl = false;
};

struct Placement {
  V2 pos;                    // the content's top-left
  Side side = SideBottom;    // after flipping
  AnchoredAlign align = AnchoredAlign::Center;
  f32 arrow_offset = 0;      // the arrow's start along the side, in its containing block's padding box
  bool arrow_hidden = true;  // no arrow, or it cannot point at the anchor's center (the reference shouldHideArrow)
  f32 available_width = 0, available_height = 0;
  f32 origin_x = 0, origin_y = 0;          // transform origin, px or (pct) percent
  bool origin_x_pct = false, origin_y_pct = false;
  bool anchor_hidden = false;  // the anchor is clipped away (hide_when_detached)
};

// Apply offsets, limit shifts, flip on collisions, then compute the available size, arrow position,
// transform origin and visibility, in that order. Start and end alignments follow the direction
// (PlacementInput::rtl): in right to left content they mirror horizontally.
Placement compute_placement(const PlacementInput& in);

// CSS variables AnchoredContent publishes (each when the content reads it): the reference's
// --ui-anchored-* names, and --ui-<name>-content-transform-origin,
// --ui-<name>-content-available-width, --ui-<name>-content-available-height,
// --ui-<name>-trigger-width, --ui-<name>-trigger-height with AnchoredProps::name.
enum AnchoredVar : u8 { AnchoredVarOrigin, AnchoredVarAvailableWidth, AnchoredVarAvailableHeight, AnchoredVarAnchorWidth,
                      AnchoredVarAnchorHeight, AnchoredVarCount };

struct AnchoredProps {
  Ref<Element*> anchor;          // the element the content is placed against (the trigger)
  bool virtual_anchor = false;   // place against anchor_rect instead (a context menu's pointer)
  Rect anchor_rect;              // window logical px
  Side side = SideBottom;
  AnchoredAlign align = AnchoredAlign::Center;
  f32 side_offset = 0;
  f32 align_offset = 0;
  bool avoid_collisions = true;
  Insets collision_padding;
  Ref<Element*> collision_boundary;  // collisions within this element's box (and the viewport)
  bool sticky_always = false;
  bool hide_when_detached = false;
  f32 arrow_padding = 0;
  Str name;  // the variables' component name ("popover", "tooltip", "select", "dropdown-menu")
  // The wrapper's dir attribute ("rtl", "ltr"; empty: the DirectionProvider's above, else inherited from
  // the document): content in a portal does not inherit the direction of its trigger. Right to
  // left, start alignment on the top and bottom sides is the right end.
  Str dir;
};

// Anchored content (the reference AnchoredContent), a component: overlay::AnchoredContent({...}, content).
// A fixed wrapper (data-ui-anchored-content-wrapper) placed with Element::offset, holding
// children[0], the content element node, cloned with
// data-side and data-align (another kind of node is wrapped in a div). The wrapper publishes the
// variables the content reads (AnchoredVar) and, hidden when detached (hide_when_detached), has
// data-detached. AnchoredArrow elements inside the content point at the anchor.
namespace detail { Node* AnchoredContent(const AnchoredProps& p); }
inline constexpr LibraryComponent<detail::AnchoredContent> AnchoredContent{};

struct AnchoredArrowProps {
  // The arrow element's classes (the component's TooltipArrow: "size-2.5 rotate-45 bg-foreground ..."); empty:
  // the default default, a 10 x 5 triangle in the text color.
  Str classes;
};

// The arrow (the reference AnchoredArrow): a span positioned on the content's edge facing the anchor, rotated
// for the side (data-side), invisible (data-hidden) when it cannot point at the anchor; the arrow
// element inside it has p.classes. A component: render overlay::AnchoredArrow({...}) inside
// AnchoredContent's content.
namespace detail { Node* AnchoredArrow(const AnchoredArrowProps& p); }
inline constexpr LibraryComponent<detail::AnchoredArrow> AnchoredArrow{};

// ---------------------------------------------------------------------------------------------
// Menus

// Arrow-key navigation among the items of a menu or list (the reference RovingFocusGroup with typeahead):
// call it from the content's KeyDown and Text handlers. ArrowDown / ArrowUp (ArrowRight / ArrowLeft
// when horizontal) move the focus to the next / previous focusable element of root's subtree whose
// role is `role` (empty: any focusable element), wrapping around when loop; Home / End to the first
// / last; Enter and Space click the focused item (buttons and links click themselves); typed text
// (Text events) moves to the next item whose text starts with what was typed in the last second
// (typeahead; a repeated letter cycles through the items starting with it). Disabled items
// (disabled, aria-disabled="true", data-disabled) are skipped. now: the UI clock (Ui::now), for the
// typeahead's timeout. Returns true (and prevents the event) when it handled it.
// Focus handlers may unmount the menu, release o's owner or close the document: menu_key reads
// nothing from o after moving the focus, and the item scrolls into view only while the document,
// root and the item survive and the item still has the focus.
struct MenuNavOptions {
  Str role = "menuitem";
  bool loop = true;
  bool horizontal = false;
  bool typeahead = true;
  bool rtl = false;  // right to left: ArrowLeft moves forward when horizontal
};
bool menu_key(Document* doc, Element* root, Event& e, u64 now, const MenuNavOptions& o = {});

// What the document's overlays hold and did, for tests and benchmarks.
struct OverlayStats {
  u32 layers = 0;      // open dismissable layers
  u32 scopes = 0;      // active focus scopes
  u32 anchored_overlays = 0;     // mounted anchored content
  u64 placements = 0;  // placements computed (compute_placement runs) since the first overlay
};
OverlayStats overlay_stats(const Document* doc);

}  // namespace overlay

#if IW_DEBUG
namespace overlay_detail {
// A component given a set value that no change reaches: takes_changes is false when it has no change
// callback and is neither read only nor disabled. It drops every edit: debug reports the site once.
template<typename T>
void check_fixed_value(const overlay::Controlled<T>& v, bool takes_changes, const char* what) {
  if (v.set && !takes_changes) detail::report_fixed_value(current_ui(), v.site, what);
}
}  // namespace overlay_detail
#endif

// ---------------------------------------------------------------------------------------------
// Runtime integration (ui/runtime.cpp)

// After the layout effects of every frame pass: follows the topmost modal layer's element with the
// inert boundary, places the mounted anchored content whose inputs changed, moves the focus the
// scopes asked for (initial, returned, pulled back). May set state (the frame renders again) and
// dirty styles (the focus moved: the frame resolves them again before it paints). Returns whether
// it moved anchored content (an Element::offset changed): what lies under a resting pointer may
// have changed, so the frame updates the hover after it paints (events_update). Without a Runtime,
// call it after flush_layout_effects.
bool overlays_frame(Document* doc);
// The Document::on_destroy fix-up: forgets el (a focus scope's return target, a pending focus, the
// modal boundary, which overlays_frame computes again).
void overlays_destroyed(Document* doc, Element* el);
// Frees the document's overlay state (after unmounting) and removes its document listeners.
void overlays_shutdown(Document* doc);

}  // namespace iw::ui
