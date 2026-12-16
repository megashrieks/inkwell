#pragma once
// Navigation Menu (inkwell ui navigation-menu.tsx on the reference NavigationMenu): a nav
// (aria-label NavigationMenuProps::label, "Main" by default) around a list of items. An item holds
// a trigger (a button: aria-expanded, aria-controls, data-state, a chevron that turns while open)
// and the content it opens, or a plain link (NavigationMenuLink with kNavigationMenuTriggerStyle).
// One item is open at a time:
// - Pointer: hovering a trigger opens its item after delay_ms, at once while another item is open or
//   within skip_delay_ms after the menu closed; leaving the trigger or the content closes it 150 ms
//   later unless the pointer reaches the content or a trigger first. A click toggles the item, and a
//   click that closed it keeps it closed under the pointer until the pointer leaves the trigger.
// - Keyboard: Enter and Space toggle the item like a click. The arrow keys, Home and End move the
//   focus among the triggers and top-level links (no wrapping). ArrowDown on the trigger of the open
//   item focuses the first link of its content, where the arrow keys move between the links; Tab
//   goes through the content right after its trigger. Escape closes the menu and gives the focus
//   back to the trigger when it was in the content.
// - Dismissal: Escape, a press outside the menu's content (not on one of its triggers), the focus
//   leaving the menu, a link selected in the content (NavigationMenuLink::on_select can keep it
//   open by calling prevent_default).
// Content shows under its item (viewport = false: the registry's desktop look) or over one viewport
// shared by the whole menu (the default): NavigationMenuList renders it below the list (the
// registry's NavigationMenuViewport classes: border, background, shadow, zoom in and out). The menu
// measures the open item's content and sets --ui-navigation-menu-viewport-width / -height / -left on
// the nav: the viewport takes that size, at the list's start or centered under the open trigger
// (viewport_align). Switching items keeps the viewport open and morphs its size (and position) to
// the new content over 300 ms; opening afresh takes the size at once. Each item's content stays in
// its item, right after its trigger in the tree (so Tab order needs no focus proxy), inside a
// transparent frame that mirrors the viewport's geometry and clips it while the viewport morphs.
// Content opened while another item was open slides in from the side of the previous one
// (data-motion from-start / from-end, the reference's motion attributes) and the content left slides
// out (to-start / to-end). Content closing stays mounted while it animates out, inert and hidden
// from assistive technology. NavigationMenuIndicator marks the open trigger (place it in the list).
// The menu remeasures when a trigger, the list or the open content changes size, so the indicator
// and the viewport follow breakpoints and content changes. Links take router targets (.to, .route:
// active while their target shows: data-active="true", aria-current="page") or a plain href.
//
//   NavigationMenu({.viewport = false},
//                  NavigationMenuList({},
//                                     NavigationMenuItem({},
//                                                        NavigationMenuTrigger({}, "Docs"),
//                                                        NavigationMenuContent({}, el(Tag::Ul, "grid w-[300px]", ...))),
//                                     NavigationMenuItem({}, NavigationMenuLink({.to = "/blog", .classes = kNavigationMenuTriggerStyle}, "Blog"))));
//
// Performance: hovering and pointer moves re-render nothing (handlers check flags); opening,
// closing and switching items re-render the menu's triggers and contents (the context changes). A
// new measure renders the nav alone (the geometry is in CSS variables its parts read).
#include "base/hash.h"
#include "ui/anim.h"
#include "ui/components/common.h"
#include "ui/icons.h"
#include "ui/layout.h"
#include "ui/overlay.h"
#include "ui/router.h"

namespace iw::ui::components {

constexpr Str kNavigationMenu = "group/navigation-menu relative flex max-w-max flex-1 items-center justify-center";
constexpr Str kNavigationMenuList = "group flex flex-1 list-none items-center justify-center gap-1";
constexpr Str kNavigationMenuItem = "relative";
// navigationMenuTriggerStyle(): triggers, and top-level links that look like them.
constexpr Str kNavigationMenuTriggerStyle =
    "group inline-flex h-8 w-max items-center justify-center rounded-none bg-background px-4 py-1.5 text-sm font-medium "
    "transition-colors outline-none hover:bg-selection hover:text-selection-foreground focus:bg-selection focus:text-selection-foreground "
    "focus-visible:ring-1 focus-visible:ring-ring disabled:pointer-events-none disabled:opacity-50 "
    "data-[state=open]:bg-selection data-[state=open]:text-selection-foreground";
constexpr Str kNavigationMenuChevron = "relative top-[1px] ms-1 size-3 transition duration-300 group-data-[state=open]:rotate-180";
// The rtl: slides mirror the motion: content after the open item comes from the left in right to left menus.
constexpr Str kNavigationMenuContent =
    "top-0 start-0 w-full p-2 pe-2.5 data-[motion=from-end]:slide-in-from-right-52 "
    "data-[motion=from-start]:slide-in-from-left-52 data-[motion=to-end]:slide-out-to-right-52 "
    "data-[motion=to-start]:slide-out-to-left-52 rtl:data-[motion=from-end]:slide-in-from-left-52 "
    "rtl:data-[motion=from-start]:slide-in-from-right-52 rtl:data-[motion=to-end]:slide-out-to-left-52 "
    "rtl:data-[motion=to-start]:slide-out-to-right-52 data-[motion^=from-]:animate-in data-[motion^=from-]:fade-in "
    "data-[motion^=to-]:animate-out data-[motion^=to-]:fade-out md:absolute md:w-auto "
    "group-data-[viewport=false]/navigation-menu:top-full group-data-[viewport=false]/navigation-menu:mt-1.5 "
    "group-data-[viewport=false]/navigation-menu:overflow-hidden group-data-[viewport=false]/navigation-menu:rounded-none "
    "group-data-[viewport=false]/navigation-menu:border group-data-[viewport=false]/navigation-menu:border-border "
    "group-data-[viewport=false]/navigation-menu:bg-popover group-data-[viewport=false]/navigation-menu:text-popover-foreground "
    "group-data-[viewport=false]/navigation-menu:shadow-lg group-data-[viewport=false]/navigation-menu:duration-200 "
    "group-data-[viewport=false]/navigation-menu:data-[state=closed]:animate-out "
    "group-data-[viewport=false]/navigation-menu:data-[state=closed]:fade-out-0 "
    "group-data-[viewport=false]/navigation-menu:data-[state=closed]:zoom-out-95 "
    "group-data-[viewport=false]/navigation-menu:data-[state=open]:animate-in "
    "group-data-[viewport=false]/navigation-menu:data-[state=open]:fade-in-0 "
    "group-data-[viewport=false]/navigation-menu:data-[state=open]:zoom-in-95";
// left-[...]: the menu measures physical offsets from the nav's left edge, in either direction.
// The nav root lifts to isolate z-50 while open or exiting so the viewport (z-0) and content
// frame (z-[1]) paint as one atomic layer above following siblings.
constexpr Str kNavigationMenuViewportWrapper =
    "absolute top-full left-[var(--ui-navigation-menu-viewport-left)] z-0 flex justify-center";
constexpr Str kNavigationMenuViewport =
    "origin-top relative mt-1.5 h-[var(--ui-navigation-menu-viewport-height)] w-full overflow-hidden "
    "rounded-none border border-border bg-popover text-popover-foreground shadow-lg data-[state=closed]:animate-out "
    "data-[state=closed]:zoom-out-95 data-[state=open]:animate-in data-[state=open]:zoom-in-90 "
    "md:w-[var(--ui-navigation-menu-viewport-width)]";
// Where an item's content shows over the shared viewport: a wrapper placed like the viewport's
// (above it) and a transparent frame with its geometry and border that clips the content.
constexpr Str kNavigationMenuFrameWrapper =
    "absolute top-full left-[var(--ui-navigation-menu-viewport-left)] z-[1] flex justify-center";
constexpr Str kNavigationMenuFrame =
    "relative mt-1.5 h-[var(--ui-navigation-menu-viewport-height)] w-full overflow-hidden rounded-none border "
    "border-transparent md:w-[var(--ui-navigation-menu-viewport-width)]";
// Added to the viewport and the frames (size) and to their wrappers (position) while the menu
// switches items: they morph to the new content.
constexpr Str kNavigationMenuMorphSize = "transition-[width,height] duration-300 ease-out";
constexpr Str kNavigationMenuMorphPosition = "transition-[left] duration-300 ease-out";
constexpr Str kNavigationMenuLink =
    "flex flex-col gap-1 rounded-none p-2 text-sm transition-colors outline-none hover:bg-selection "
    "hover:text-selection-foreground focus:bg-selection focus:text-selection-foreground focus-visible:ring-1 focus-visible:ring-ring "
    "data-[active=true]:bg-selection data-[active=true]:text-selection-foreground "
    "[&_svg:not([class*='size-'])]:size-4 [&_svg:not([class*='text-'])]:text-muted-foreground "
    "hover:[&_svg:not([class*='text-'])]:text-selection-foreground "
    "focus:[&_svg:not([class*='text-'])]:text-selection-foreground "
    "data-[active=true]:[&_svg:not([class*='text-'])]:text-selection-foreground";
constexpr Str kNavigationMenuIndicator =
    "top-full z-[1] flex h-1.5 items-end justify-center overflow-hidden data-[state=hidden]:animate-out "
    "data-[state=hidden]:fade-out data-[state=visible]:animate-in data-[state=visible]:fade-in";
constexpr Str kNavigationMenuIndicatorArrow = "relative top-[60%] h-2 w-2 rotate-45 rounded-tl-sm bg-border shadow-md";
// kNavigationMenuIndicator after the reference's inline style of the indicator: under the open trigger, as
// wide as it.
constexpr Str kNavigationMenuIndicatorPlaced =
    "absolute left-[var(--ui-navigation-menu-indicator-offset)] w-[var(--ui-navigation-menu-indicator-size)] "
    "top-full z-[1] flex h-1.5 items-end justify-center overflow-hidden data-[state=hidden]:animate-out "
    "data-[state=hidden]:fade-out data-[state=visible]:animate-in data-[state=visible]:fade-in";

// Where the shared viewport sits below the list.
enum class NavigationMenuViewportAlign : u8 {
  Start,    // at the list's start (the reference)
  Trigger,  // centered under the open item's trigger, kept inside the list
};

struct NavigationMenuProps {
  overlay::Controlled<Str> value;  // set: controlled, the open item's value (empty: none)
  Str default_value;  // the item open at first, uncontrolled
  // An item opened (its value) or the menu closed (empty). v is valid during the call only: copy it to keep it, String(v).
  Fn<void(Str value)> on_value_change;
  f64 delay_ms = 200;       // hovering a trigger opens its item after this long (the reference's delayDuration)
  f64 skip_delay_ms = 300;  // after the menu closed, hovering opens at once for this long
  bool viewport = true;     // content in a viewport below the menu, else under its item
  NavigationMenuViewportAlign viewport_align = NavigationMenuViewportAlign::Start;
  Str label = "Main";       // the nav's aria-label
  Str classes;
  void own() { value.own(); }  // component calls it: copies a String value (overlay::Controlled)
};

struct NavigationMenuItemProps {
  Str value;  // identifies the item (NavigationMenuProps::value); empty: a generated one
  Str classes;
};

struct NavigationMenuTriggerProps {
  bool disabled = false;
  Str classes;
};

struct NavigationMenuLinkProps {
  Str to;                        // a router target (LinkProps::to: absolute or relative), or
  const Route* route = nullptr;  // a route without params
  bool end = false;              // a router link is active on its exact path only
  Str href;                      // a plain link's href (no router; "#" when empty)
  bool active = false;           // a plain link: the current page
  // The link was selected (clicked, or Enter): prevent_default keeps the menu open.
  Fn<void(Event&)> on_select;
  Str classes;
};

struct NavigationMenuIndicatorProps {
  Str classes;
};

namespace detail {

inline u64 nav_menu_key(Str value) { return value.len() ? hash_of(value) | 1 : 0; }

// An item's record, for the handlers of its trigger, content and links.
struct NavMenuItemRec {
  u64 key = 0;
  Str value;               // its value (props, or its generated id), valid while it is mounted
  Ref<Element*> trigger;   // its trigger element
  Ref<Element*> content;   // its content element (null while closed)
  bool was_escape_close = false;  // Escape closed it: hovering its trigger does not reopen it
};

// What the menu measured for its open item: the indicator under the trigger, the shared viewport
// (in the list's positioned wrapper).
struct NavMenuGeometry {
  f32 indicator_x = 0, indicator_w = 0;
  f32 x = 0, w = 0, h = 0;
  bool operator==(const NavMenuGeometry&) const = default;
};

// The root's record: what its handlers and timers need (they capture its Ref).
struct NavMenuRec {
  Ui* ui = nullptr;
  overlay::ControllableSetter<Str> set;  // the open item's value: the parent's, or the menu's own
  StateHandle<NavMenuGeometry> geometry;
  bool viewport = true;
  NavigationMenuViewportAlign align = NavigationMenuViewportAlign::Start;
  u64 value = 0;         // the value of the last render
  f64 delay_ms = 200, skip_delay_ms = 300;
  TimerId open_timer, close_timer, skip_timer;
  bool open_delayed = true;            // hovering waits delay_ms (the reference's isOpenDelayed)
  Ref<NavMenuItemRec> timer_item;      // what the open timer opens
  Ref<NavMenuItemRec> open_item;       // the open item (its last render said so)
  u64 requested = 0;                   // the last value set, and its item's position in the list
  i32 requested_index = -1;
  u64 cur = 0, prev = 0;               // the value and the one before (the reference's previousValue)
  i32 cur_index = -1, prev_index = -1; // their positions (-1: none, or not known)
  u32 mounted_panels = 0;              // content/viewport panels still mounted (including during exit)
  StateHandle<u32> panel_tick;         // bumped when the last closing panel unmounts to drop z-50
};

struct NavMenuCtx {
  Ref<NavMenuRec> rec;
  Ref<Element*> root;   // the nav element
  u64 value = 0, previous = 0;
  i32 index = -1, previous_index = -1;
  bool viewport = true;
  bool operator==(const NavMenuCtx& o) const {
    return rec.index == o.rec.index && rec.gen == o.rec.gen && root.index == o.root.index && root.gen == o.root.gen &&
           value == o.value && previous == o.previous && index == o.index && previous_index == o.previous_index &&
           viewport == o.viewport;
  }
};
inline const Context<NavMenuCtx> kNavMenuContext{};

struct NavMenuItemCtx {
  Ref<NavMenuItemRec> rec;
  Ref<Element*> trigger;
  u64 key = 0;
  Str trigger_id, content_id;
  bool operator==(const NavMenuItemCtx& o) const {
    return rec.index == o.rec.index && rec.gen == o.rec.gen && trigger.index == o.trigger.index &&
           trigger.gen == o.trigger.gen && key == o.key && trigger_id == o.trigger_id && content_id == o.content_id;
  }
};
inline const Context<NavMenuItemCtx> kNavMenuItemContext{};

// Inside an item's content: its links close the menu when selected.
struct NavMenuContentCtx {
  Ref<NavMenuRec> menu;
  Ref<NavMenuItemRec> item;
  bool inside = false;
  bool operator==(const NavMenuContentCtx& o) const {
    return menu.index == o.menu.index && menu.gen == o.menu.gen && item.index == o.item.index &&
           item.gen == o.item.gen && inside == o.inside;
  }
};
inline const Context<NavMenuContentCtx> kNavMenuContentContext{};

inline u64 nav_menu_current(const NavMenuRec& m) { return nav_menu_key(m.set.current()); }

// The position of a trigger's item among the list's items (data-motion compares them).
inline i32 nav_menu_index(const Element* trigger) {
  const Element* li = trigger ? trigger->parent : nullptr;
  if (!li || !li->parent) return -1;
  i32 i = 0;
  for (const Element* e = li->parent->first; e && e != li; e = e->next) i++;
  return i;
}

inline bool nav_menu_inside(const Element* root, const Element* el) {
  for (; el; el = el->parent)
    if (el == root) return true;
  return false;
}

// Opens item (null: closes the menu): asks the parent when controlled, else sets the value. A
// pending delayed open or close is dropped: what the user did last decides. on_value_change runs
// last and may release the menu: callers fetch their records again before using them, and the
// value it gets is a copy (an item's value lives in its props or hooks, which the unmount frees).
inline void nav_menu_set(NavMenuRec& m, NavMenuItemRec* item) {
  m.ui->clear_timer(m.open_timer);
  m.ui->clear_timer(m.close_timer);
  u64 key = item ? item->key : 0;
  m.requested = key;
  m.requested_index = item ? nav_menu_index(item->trigger.get()) : -1;
  if (key == nav_menu_current(m)) return;
  m.set(item ? item->value : Str());
}

// Measures the open item: the trigger's offset and width in the list's positioned wrapper (the
// indicator's track), and in a viewport its content's size and the viewport's offset. Sets the
// menu's geometry when it changed (the nav renders again with new CSS variables).
inline void nav_menu_measure(Ref<NavMenuRec> rec) {
  NavMenuRec* m = rec.ptr();
  NavMenuItemRec* it = m && m->value ? m->open_item.ptr() : nullptr;
  Element* trigger = it && it->key == m->value ? it->trigger.get() : nullptr;
  Element* list = trigger && trigger->parent ? trigger->parent->parent : nullptr;
  Element* track = list ? list->parent : nullptr;
  if (!track) return;
  NavMenuGeometry g = m->geometry.get();
  f32 x = 0;
  for (Element* e = trigger; e != track; e = e->parent) x += e->rect.x0;
  g.indicator_x = x;
  g.indicator_w = trigger->rect.w();
  if (Element* content = m->viewport ? it->content.get() : nullptr) {
    g.w = content->rect.w();
    g.h = content->rect.h();
    g.x = 0;
    if (m->align == NavigationMenuViewportAlign::Trigger)
      g.x = max(0.0f, min(x + g.indicator_w * 0.5f - g.w * 0.5f, track->rect.w() - g.w));
  }
  if (!(g == m->geometry.get())) m->geometry.set(g);
}

// After a render of the menu: watches the list and the open content for size changes (the
// triggers watch themselves) and measures.
inline void nav_menu_observe(Ref<NavMenuRec> rec) {
  NavMenuRec* m = rec.ptr();
  NavMenuItemRec* it = m && m->value ? m->open_item.ptr() : nullptr;
  Element* trigger = it && it->key == m->value ? it->trigger.get() : nullptr;
  if (!trigger) return;
  Fn<void(Element*)> measure = [rec](Element*) { nav_menu_measure(rec); };
  if (Element* list = trigger->parent ? trigger->parent->parent : nullptr) layout_observe(list, measure);
  if (Element* content = it->content.get()) layout_observe(content, measure);
  nav_menu_measure(rec);
}

inline void nav_menu_start_close(Ref<NavMenuRec> rec) {
  NavMenuRec* m = rec.ptr();
  if (!m) return;
  m->ui->clear_timer(m->close_timer);
  m->close_timer = m->ui->set_timeout(
      [rec] {
        if (NavMenuRec* r = rec.ptr()) nav_menu_set(*r, nullptr);
      },
      150);
}

inline void nav_menu_cancel_close(Ref<NavMenuRec> rec) {
  if (NavMenuRec* m = rec.ptr()) m->ui->clear_timer(m->close_timer);
}

// The reference's onTriggerEnter: at once while the menu is open (or just closed), else after the delay.
inline void nav_menu_trigger_enter(Ref<NavMenuRec> rec, Ref<NavMenuItemRec> item) {
  NavMenuRec* m = rec.ptr();
  NavMenuItemRec* it = item.ptr();
  if (!m || !it) return;
  m->ui->clear_timer(m->open_timer);
  if (!m->open_delayed) {
    m->ui->clear_timer(m->close_timer);
    nav_menu_set(*m, it);
    return;
  }
  if (nav_menu_current(*m) == it->key) {  // back from its content: it stays open
    m->ui->clear_timer(m->close_timer);
    return;
  }
  // The pointer left another trigger for this one: its pending close would cancel this open.
  m->ui->clear_timer(m->close_timer);
  m->timer_item = item;
  m->open_timer = m->ui->set_timeout(
      [rec] {
        NavMenuRec* r = rec.ptr();
        NavMenuItemRec* t = r ? r->timer_item.ptr() : nullptr;
        if (!t) return;
        r->ui->clear_timer(r->close_timer);
        nav_menu_set(*r, t);
      },
      m->delay_ms);
}

inline void nav_menu_trigger_leave(Ref<NavMenuRec> rec) {
  NavMenuRec* m = rec.ptr();
  if (!m) return;
  m->ui->clear_timer(m->open_timer);
  nav_menu_start_close(rec);
}

// Closes the menu from an item's content (Escape, a press outside, a link selected): the focus
// goes back to the trigger when it was in the content.
inline void nav_menu_dismiss(Ref<NavMenuRec> rec, Ref<NavMenuItemRec> item) {
  NavMenuRec* m = rec.ptr();
  if (!m) return;
  NavMenuItemRec* it = item.ptr();
  Element* content = it ? it->content.get() : nullptr;
  Document* doc = m->ui->document();
  bool inside = content && doc && nav_menu_inside(content, doc->focus);
  nav_menu_set(*m, nullptr);
  // The callback may have unmounted the menu or moved the focus itself.
  m = rec.ptr();
  it = item.ptr();
  if (!m || !it || !inside || m->ui->document() != doc) return;
  content = it->content.get();
  Element* trigger = it->trigger.get();
  if (content && trigger && nav_menu_inside(content, doc->focus)) focus(doc, trigger, last_input_keyboard(doc));
}

// The items of a focus group: a list's triggers and the links not inside content, a content's
// links. nav_menu_next_item returns the item after el in tree order (el null: the first), not
// looking inside items, content or viewports.
inline bool nav_menu_is_item(const Element* el, bool content, bool* skip) {
  const Attr* slot = find_attr(el, "data-slot");
  Str s = slot ? slot->value : Str();
  *skip = s == "navigation-menu-content" || s == "navigation-menu-viewport";
  return s == "navigation-menu-link" || (!content && s == "navigation-menu-trigger");
}
inline Element* nav_menu_next_item(Element* group, Element* el, bool content) {
  Element* at = el ? el : group;
  bool descend = !el;
  for (;;) {
    if (descend && at->first) {
      at = at->first;
    } else {
      while (at != group && !at->next) at = at->parent;
      if (at == group) return nullptr;
      at = at->next;
    }
    bool skip = false;
    if (nav_menu_is_item(at, content, &skip)) return at;
    descend = !skip;
  }
}

// The reference's FocusGroup: the arrow keys move the focus to the next or previous item without
// wrapping, Home and End to the first and the last. Returns whether it handled the key.
inline bool nav_menu_focus_key(Ui* ui, Event& e, Element* group, bool content) {
  using platform::Key;
  Key k = e.key;
  bool arrow = k == Key::Left || k == Key::Right || k == Key::Up || k == Key::Down;
  if (!group || e.prevented || (!arrow && k != Key::Home && k != Key::End)) return false;
  Element *first = nullptr, *last = nullptr, *before = nullptr, *after = nullptr;
  bool seen = false;
  for (Element* el = nav_menu_next_item(group, nullptr, content); el; el = nav_menu_next_item(group, el, content)) {
    bool self = el == e.target;
    seen |= self;
    if (!is_focusable(el)) continue;
    if (!first) first = el;
    last = el;
    if (self) continue;
    if (!seen) before = el;
    else if (!after) after = el;
  }
  if (!seen) return false;
  e.prevent_default();
  bool back = k == Key::Left || k == Key::Up;
  Element* to = k == Key::Home ? first : k == Key::End ? last : back ? before : after;
  Document* doc = ui->document();
  if (to && to != doc->focus) focus(doc, to, last_input_keyboard(doc));
  return true;
}

inline Node* NavigationMenuView(const NavigationMenuProps& p) {
#if IW_DEBUG
  overlay_detail::check_fixed_value(p.value, bool(p.on_value_change),
                                    "NavigationMenu: .value with no on_value_change drops every change; "
                                    "use .default_value for a starting value");
#endif
  auto open_value = overlay::use_controllable_state(p.value, p.default_value, p.on_value_change);
  StateHandle<NavMenuGeometry> geometry = use_state(NavMenuGeometry{});
  StateHandle<u32> panel_tick = use_state(0u);
  (void)panel_tick.get();
  Ref<NavMenuRec> rec = use_ref(NavMenuRec{});
  Ref<Element*> root = use_ref<Element*>(nullptr);
  Ref<u32> renders = use_ref(0u);
  renders.set(renders.get() + 1);
  NavMenuRec& m = rec.get();
  u64 value = nav_menu_key(open_value.value);
  m.ui = &current_ui();
  m.set = open_value.set;
  m.geometry = geometry;
  m.panel_tick = panel_tick;
  m.viewport = p.viewport;
  m.align = p.viewport_align;
  m.delay_ms = p.delay_ms;
  m.skip_delay_ms = p.skip_delay_ms;
  m.value = value;
  if (value != m.cur) {  // usePrevious, with the positions the changes asked for
    m.prev = m.cur;
    m.prev_index = m.cur_index;
    m.cur = value;
    m.cur_index = value && value == m.requested ? m.requested_index : -1;
  }
  bool open = value != 0;
  // While open, hovering another trigger opens it at once; skip_delay_ms after closing, the delay
  // applies again.
  use_effect(
      [rec, open] {
        NavMenuRec* r = rec.ptr();
        if (!r) return;
        r->ui->clear_timer(r->skip_timer);
        r->skip_timer = {};
        if (open) {
          if (r->skip_delay_ms > 0) r->open_delayed = false;
          return;
        }
        r->skip_timer = r->ui->set_timeout(
            [rec] {
              if (NavMenuRec* q = rec.ptr()) q->open_delayed = true;
            },
            r->skip_delay_ms);
      },
      open);
  use_effect([rec] {
    return [rec] {
      NavMenuRec* r = rec.ptr();
      if (!r) return;
      r->ui->clear_timer(r->open_timer);
      r->ui->clear_timer(r->close_timer);
      r->ui->clear_timer(r->skip_timer);
    };
  });
  // Each render (an item opened, the props changed) measures the open item after layout.
  use_layout_effect([rec] { nav_menu_observe(rec); }, renders.get());
  NavMenuCtx c;
  c.rec = rec;
  c.root = root;
  c.value = value;
  c.previous = m.prev;
  c.index = m.cur_index;
  c.previous_index = m.prev_index;
  c.viewport = p.viewport;
  NavMenuGeometry g = geometry.get();
  bool elevated = open || m.mounted_panels > 0;
  Str nav_base = elevated ? merge(kNavigationMenu, "isolate z-50") : kNavigationMenu;
  Node* nav = el(Tag::Nav, merge(nav_base, p.classes), children())
                  ->ref(root)
                  ->aria("label", p.label)
                  ->data("orientation", "horizontal")
                  ->data("slot", "navigation-menu")
                  ->data("viewport", p.viewport ? Str("true") : Str("false"))
                  ->var("--ui-navigation-menu-indicator-offset", fmt("%gpx", (f64)g.indicator_x))
                  ->var("--ui-navigation-menu-indicator-size", fmt("%gpx", (f64)g.indicator_w));
  // Unset until the first measure: the first content lays out against the list, not a 0 px frame.
  if (p.viewport && g.w > 0)
    nav->var("--ui-navigation-menu-viewport-left", fmt("%gpx", (f64)g.x))
        ->var("--ui-navigation-menu-viewport-width", fmt("%gpx", (f64)g.w))
        ->var("--ui-navigation-menu-viewport-height", fmt("%gpx", (f64)g.h));
  return provide(kNavMenuContext, c, nav);
}

inline Node* NavigationMenuItemView(const NavigationMenuItemProps& p) {
  const NavMenuCtx& c = use_context(kNavMenuContext);
  Str trigger_id = use_id(), content_id = use_id();
  Ref<NavMenuItemRec> rec = use_ref(NavMenuItemRec{});
  Ref<Element*> trigger = use_ref<Element*>(nullptr);
  NavMenuItemRec& r = rec.get();
  r.value = p.value.len() ? p.value : trigger_id;
  r.key = nav_menu_key(r.value);
  r.trigger = trigger;
  if (c.value == r.key)
    if (NavMenuRec* m = c.rec.ptr()) m->open_item = rec;
  NavMenuItemCtx ic;
  ic.rec = rec;
  ic.trigger = trigger;
  ic.key = r.key;
  ic.trigger_id = trigger_id;
  ic.content_id = content_id;
  // In a viewport, content is placed against the list (the reference renders it after the list).
  Str cls = merge(c.viewport ? Str("relative static") : kNavigationMenuItem, p.classes);
  return provide(kNavMenuItemContext, ic, el(Tag::Li, cls, children())->data("slot", "navigation-menu-item"));
}

// What a trigger's handlers need.
struct NavMenuTriggerRec {
  Ref<NavMenuRec> menu;
  Ref<NavMenuItemRec> item;
  bool disabled = false;
  bool was_click_close = false;          // a click closed it: no reopening under the pointer
  bool has_pointer_move_opened = false;  // a pointer move asked to open it already
};

inline Node* NavigationMenuTriggerView(const NavigationMenuTriggerProps& p) {
  const NavMenuCtx& c = use_context(kNavMenuContext);
  const NavMenuItemCtx& it = use_context(kNavMenuItemContext);
  Ref<NavMenuTriggerRec> tr = use_ref(NavMenuTriggerRec{});
  NavMenuTriggerRec& t = tr.get();
  t.menu = c.rec;
  t.item = it.rec;
  t.disabled = p.disabled;
  // A trigger changing size (its label, a breakpoint) moves the indicator and the viewport.
  use_layout_effect([menu = c.rec, trigger = it.trigger] {
    if (Element* el = trigger.get()) layout_observe(el, [menu](Element*) { nav_menu_measure(menu); });
  });
  bool open = it.key && c.value == it.key;
  Node* b = el(Tag::Button, merge(kNavigationMenuTriggerStyle, p.classes), children(),
                  icon(kNavigationMenuChevron, icons::ChevronDown)->aria("hidden", "true"))
                ->ref(it.trigger)
                ->attr("type", "button")
                ->attr("id", it.trigger_id)
                ->data("state", overlay::data_state(open))
                ->aria("expanded", open ? Str("true") : Str("false"))
                ->aria("controls", it.content_id)
                ->data("slot", "navigation-menu-trigger");
  if (p.disabled) b->disabled()->data("disabled", "");
  return b
      ->on_pointer_enter([tr] {
        NavMenuTriggerRec* x = tr.ptr();
        if (!x) return;
        x->was_click_close = false;
        if (NavMenuItemRec* i = x->item.ptr()) i->was_escape_close = false;
      })
      ->on(EventType::PointerMove,
           [tr](Event&) {
             NavMenuTriggerRec* x = tr.ptr();
             NavMenuItemRec* i = x ? x->item.ptr() : nullptr;
             if (!i || x->disabled || x->was_click_close || i->was_escape_close || x->has_pointer_move_opened) return;
             // Its own state first: opening runs on_value_change, which may release x.
             x->has_pointer_move_opened = true;
             nav_menu_trigger_enter(x->menu, x->item);
           })
      ->on_pointer_leave([tr] {
        NavMenuTriggerRec* x = tr.ptr();
        if (!x || x->disabled) return;
        x->has_pointer_move_opened = false;
        nav_menu_trigger_leave(x->menu);
      })
      ->on_click([tr] {
        NavMenuTriggerRec* x = tr.ptr();
        NavMenuRec* m = x ? x->menu.ptr() : nullptr;
        NavMenuItemRec* i = x ? x->item.ptr() : nullptr;
        if (!m || !i) return;
        bool was_open = nav_menu_current(*m) == i->key;
        x->was_click_close = was_open;
        nav_menu_set(*m, was_open ? nullptr : i);
      })
      ->on_key_down([tr](Event& e) {
        NavMenuTriggerRec* x = tr.ptr();
        NavMenuRec* m = x ? x->menu.ptr() : nullptr;
        NavMenuItemRec* i = x ? x->item.ptr() : nullptr;
        if (!m || !i || e.key != platform::Key::Down || nav_menu_current(*m) != i->key) return;
        // The entry key: into the content (the reference's onEntryKeyDown).
        e.prevent_default();
        Element *first = nullptr, *last = nullptr;
        if (Element* content = i->content.get()) overlay::tabbable_edges(content, &first, &last);
        Document* doc = m->ui->document();
        if (first) focus(doc, first, last_input_keyboard(doc));
      });
}

// What a content's handlers need.
struct NavMenuContentRec {
  Ref<NavMenuRec> menu;
  Ref<NavMenuItemRec> item;
  Ref<Element*> root;  // the menu's nav element
};

inline Node* NavigationMenuContentView(const Str& classes) {
  const NavMenuCtx& c = use_context(kNavMenuContext);
  const NavMenuItemCtx& it = use_context(kNavMenuItemContext);
  bool selected = it.key && c.value == it.key;
  bool was = it.key && c.previous == it.key;
  // the reference's motion attribute: the direction of a switch between items, for the content entering
  // and the one leaving (none when the menu opens or closes); others keep the last one.
  enum : u8 { kNone, kFromStart, kFromEnd, kToStart, kToEnd };
  Ref<u8> last = use_ref<u8>(kNone);
  u8 motion = last.get();
  if (selected || was) {
    motion = kNone;
    if (c.index != c.previous_index) {
      if (selected && c.previous_index != -1) motion = c.index > c.previous_index ? kFromEnd : kFromStart;
      else if (was && c.index != -1) motion = c.index > c.previous_index ? kToStart : kToEnd;
    }
    last.set(motion);
  }
  PresenceState pr = use_presence(selected);
  use_effect(
      [menu = c.rec, mounted = pr.mounted]() -> Fn<void()> {
        if (!mounted) return {};
        if (NavMenuRec* r = menu.ptr()) ++r->mounted_panels;
        return [menu] {
          if (NavMenuRec* r = menu.ptr()) {
            if (r->mounted_panels) --r->mounted_panels;
            if (!r->mounted_panels && !r->value && r->panel_tick.alive())
              r->panel_tick.set(r->panel_tick.get() + 1);
          }
        };
      },
      pr.mounted);
  Ref<Element*> frame = use_ref<Element*>(nullptr);
  if (NavMenuItemRec* r = it.rec.ptr()) r->content = pr.ref;
  Ref<NavMenuContentRec> cr = use_ref(NavMenuContentRec{});
  NavMenuContentRec& x = cr.get();
  x.menu = c.rec;
  x.item = it.rec;
  x.root = c.root;
  bool viewport = c.viewport;
  overlay::Layer* layer = overlay::use_dismissable_layer(
      viewport ? frame : pr.ref,
      {.open = pr.open,
       .on_escape_key_down =
           [cr](Event&) {
             NavMenuContentRec* q = cr.ptr();
             if (NavMenuItemRec* i = q ? q->item.ptr() : nullptr) i->was_escape_close = true;
           },
       // A press on one of the menu's triggers or on its viewport is no press outside: the trigger
       // toggles or switches, the viewport is part of the open content.
       .on_pointer_down_outside =
           [cr](Event& e) {
             NavMenuContentRec* q = cr.ptr();
             Element* root = q ? q->root.get() : nullptr;
             for (Element* el = e.target; el && el != root; el = el->parent) {
               const Attr* slot = find_attr(el, "data-slot");
               if (slot && (slot->value == "navigation-menu-trigger" || slot->value == "navigation-menu-viewport") &&
                   nav_menu_inside(root, el)) {
                 e.prevent_default();
                 return;
               }
             }
           },
       // The focus moving to another part of the menu keeps it open.
       .on_focus_outside =
           [cr](Event& e) {
             NavMenuContentRec* q = cr.ptr();
             if (q && nav_menu_inside(q->root.get(), e.target)) e.prevent_default();
           },
       .on_dismiss =
           [cr] {
             if (NavMenuContentRec* q = cr.ptr()) nav_menu_dismiss(q->menu, q->item);
           }});
  if (!pr.mounted) return nullptr;
  static constexpr Str kMotion[] = {Str(), "from-start", "from-end", "to-start", "to-end"};
  Ui* u = &current_ui();
  NavMenuContentCtx cc;
  cc.menu = c.rec;
  cc.item = it.rec;
  cc.inside = true;
  Str cls = merge(kNavigationMenuContent, classes);
  // Over the shared viewport, content opening or closing with the menu zooms along with it.
  if (viewport && motion == kNone) {
    if (!c.value) cls = merge(cls, "origin-top animate-out zoom-out-95");
    else if (selected && !c.previous) cls = merge(cls, "origin-top animate-in zoom-in-90");
  }
  Ref<Element*> content = pr.ref;
  Node* n = div(cls, overlay::layer_scope(layer, provide(kNavMenuContentContext, cc, children())))
                ->ref(content)
                ->attr("id", it.content_id)
                ->aria("labelledby", it.trigger_id)
                ->data("orientation", "horizontal")
                ->data("state", overlay::data_state(pr.open))
                ->data("slot", "navigation-menu-content")
                ->on_key_down([u, content](Event& e) { nav_menu_focus_key(u, e, content.get(), true); });
  // Closing, it only animates: no focus, no press, nothing for assistive technology.
  if (!pr.open) n->attr("inert", "")->aria("hidden", "true");
  if (motion != kNone) n->data("motion", kMotion[motion]);
  auto enter = [cr] {
    if (NavMenuContentRec* q = cr.ptr()) nav_menu_cancel_close(q->menu);
  };
  auto leave = [cr] {
    if (NavMenuContentRec* q = cr.ptr()) nav_menu_start_close(q->menu);
  };
  if (!viewport) return n->on_pointer_enter(enter)->on_pointer_leave(leave);
  // Over the viewport: a frame with its geometry clips the content while it morphs.
  bool morph = c.value && c.previous;
  Node* f = div(morph ? merge(kNavigationMenuFrame, kNavigationMenuMorphSize) : kNavigationMenuFrame, n)
                ->ref(frame)
                ->on_pointer_enter(enter)
                ->on_pointer_leave(leave);
  Str wrap = morph ? merge(kNavigationMenuFrameWrapper, kNavigationMenuMorphPosition) : kNavigationMenuFrameWrapper;
  return div(pr.open ? wrap : merge(wrap, "pointer-events-none"), f);
}

// The viewport the items' content shows over (rendered by NavigationMenuList, after the list): it
// stays open while the menu switches items and morphs to the new content's size.
inline Node* NavigationMenuViewportView() {
  const NavMenuCtx& c = use_context(kNavMenuContext);
  PresenceState pr = use_presence(c.viewport && c.value != 0);
  use_effect(
      [menu = c.rec, mounted = pr.mounted]() -> Fn<void()> {
        if (!mounted) return {};
        if (NavMenuRec* r = menu.ptr()) ++r->mounted_panels;
        return [menu] {
          if (NavMenuRec* r = menu.ptr()) {
            if (r->mounted_panels) --r->mounted_panels;
            if (!r->mounted_panels && !r->value && r->panel_tick.alive())
              r->panel_tick.set(r->panel_tick.get() + 1);
          }
        };
      },
      pr.mounted);
  if (!pr.mounted) return nullptr;
  bool morph = c.value && c.previous;
  Ref<NavMenuRec> rec = c.rec;
  Node* v = div(morph ? merge(kNavigationMenuViewport, kNavigationMenuMorphSize) : kNavigationMenuViewport)
                ->ref(pr.ref)
                ->aria("hidden", "true")
                ->data("state", overlay::data_state(pr.open))
                ->data("orientation", "horizontal")
                ->data("slot", "navigation-menu-viewport")
                ->on_pointer_enter([rec] { nav_menu_cancel_close(rec); })
                ->on_pointer_leave([rec] { nav_menu_start_close(rec); });
  Str wrap = morph ? merge(kNavigationMenuViewportWrapper, kNavigationMenuMorphPosition) : kNavigationMenuViewportWrapper;
  return div(pr.open ? wrap : merge(wrap, "pointer-events-none"), v);
}

// What a link's click needs.
struct NavMenuLinkRec {
  Fn<void(Event&)> on_select;
  Ref<NavMenuRec> menu;
  Ref<NavMenuItemRec> item;
  bool inside = false;
};

inline Node* NavigationMenuLinkView(const NavigationMenuLinkProps& p) {
  const NavMenuContentCtx& cc = use_context(kNavMenuContentContext);
  Ref<NavMenuLinkRec> lr = use_ref(NavMenuLinkRec{});
  NavMenuLinkRec& r = lr.get();
  r.on_select = p.on_select;
  r.menu = cc.menu;
  r.item = cc.item;
  r.inside = cc.inside;
  Node* a = el(Tag::A, merge(kNavigationMenuLink, p.classes), children())->data("slot", "navigation-menu-link");
  if (p.to.len() || p.route) {
    link_anchor(a, use_link({.to = p.to, .route = p.route, .end = p.end}));
  } else {
    a->attr("href", p.href.len() ? p.href : Str("#"));
    if (p.active) a->data("active", "true")->aria("current", "page");
  }
  return a->on_click([lr](Event& e) {
    NavMenuLinkRec* x = lr.ptr();
    if (!x) return;
    Event sel;
    sel.type = EventType::Click;
    sel.target = sel.current = e.current;
    sel.mods = e.mods;
    if (Fn<void(Event&)> select = x->on_select) {
      select(sel);
      x = lr.ptr();  // the callback may have unmounted the link
      if (!x) return;
    }
    // A selected link closes the content it is in, unless prevented (or a Cmd click).
    if (sel.prevented || !x->inside || (e.mods & platform::ModSuper)) return;
    nav_menu_dismiss(x->menu, x->item);
  });
}

inline Node* NavigationMenuIndicatorView(const NavigationMenuIndicatorProps& p) {
  const NavMenuCtx& c = use_context(kNavMenuContext);
  bool visible = c.value != 0;
  PresenceState pr = use_presence(visible);
  if (!pr.mounted) return nullptr;
  // Under the open trigger: the menu measures it (--ui-navigation-menu-indicator-offset / -size).
  return div(merge(kNavigationMenuIndicatorPlaced, p.classes), div(kNavigationMenuIndicatorArrow))
      ->ref(pr.ref)
      ->aria("hidden", "true")
      ->data("state", visible ? Str("visible") : Str("hidden"))
      ->data("orientation", "horizontal")
      ->data("slot", "navigation-menu-indicator");
}

}  // namespace detail

// <NavigationMenu viewport=...>: its children are a NavigationMenuList.
template<typename... C> Node* NavigationMenu(const NavigationMenuProps& p, C&&... children) {
  return component(detail::NavigationMenuView, p, forward<C>(children)...);
}

struct NavigationMenuPartProps {
  Str classes;
};

// The list of items (the reference wraps it in a positioned element: the indicator's track, where
// the shared viewport shows below the list). The arrow keys, Home and End move the focus among its
// triggers and links.
template<typename... C> Node* NavigationMenuList(const NavigationMenuPartProps& p, C&&... children) {
  Ui* u = &current_ui();
  return div("relative",
                el(Tag::Ul, detail::merge(kNavigationMenuList, p.classes), forward<C>(children)...)
                    ->data("orientation", "horizontal")
                    ->data("slot", "navigation-menu-list")
                    ->on_key_down([u](Event& e) { detail::nav_menu_focus_key(u, e, e.current, false); }),
                component(detail::NavigationMenuViewportView));
}

// An item: a NavigationMenuTrigger and a NavigationMenuContent, or a NavigationMenuLink.
template<typename... C> Node* NavigationMenuItem(const NavigationMenuItemProps& p, C&&... children) {
  return component(detail::NavigationMenuItemView, p, forward<C>(children)...);
}

// The item's button (its children are the label; the chevron follows).
template<typename... C> Node* NavigationMenuTrigger(const NavigationMenuTriggerProps& p, C&&... children) {
  return component(detail::NavigationMenuTriggerView, p, forward<C>(children)...);
}

// What the item shows while open (mounted while open and while it animates out).
template<typename... C> Node* NavigationMenuContent(const NavigationMenuPartProps& p, C&&... children) {
  return component(detail::NavigationMenuContentView, p.classes, forward<C>(children)...);
}

// <NavigationMenuLink asChild><Link/></NavigationMenuLink>: an anchor (focusable, Enter activates
// it), a router link with .to or .route.
template<typename... C> Node* NavigationMenuLink(const NavigationMenuLinkProps& p, C&&... children) {
  return component(detail::NavigationMenuLinkView, p, forward<C>(children)...);
}

// The open trigger's marker, in the list: visible while an item is open.
inline Node* NavigationMenuIndicator(const NavigationMenuIndicatorProps& p = {}) {
  return component(detail::NavigationMenuIndicatorView, p);
}

}  // namespace iw::ui::components
