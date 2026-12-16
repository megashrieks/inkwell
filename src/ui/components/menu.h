#pragma once
// Menus: the shared menu core (the reference's Menu), DropdownMenu and ContextMenu (inkwell ui
// dropdown-menu.tsx, context-menu.tsx) on the overlay primitives (ui/overlay.h).
//
// The core is what every menu family shares; a family is a root part, a trigger, a content
// wrapper and a MenuStyle (its classes and data-slot names), and it reuses everything else:
//   - Levels (detail::MenuLevel): a root menu or a submenu between renders, in a ref its handlers
//     and timers reach. use_menu_level makes one; MenuSub makes the submenu levels.
//   - Content (detail::menu_content): presence, a dismissable layer, a focus scope, the anchored
//     placement (any AnchoredProps: a trigger, or a virtual anchor at the pointer for a context
//     menu) and the keys, in a portal.
//   - Items (detail::menu_item_node): what an item does under the pointer and when selected.
//   - Parts: MenuItem, MenuCheckboxItem, MenuRadioGroup, MenuRadioItem, MenuSub, MenuSubTrigger,
//     MenuSubContent take their classes from the family's style; the families export them under
//     their own names (DropdownMenuItem...). Labels, groups, separators and shortcuts are plain
//     elements with the family's slot names.
// DropdownMenu and ContextMenu are two such families. Menubar (its menus are levels without modal,
// one per trigger) and Select (role="option" items, the same pointer and typeahead rules) build on
// these.
//
// Behavior (the reference's):
//   - The content (role="menu", aria-orientation vertical) renders in a portal into the top layer,
//     anchored, with data-side, data-align and the --ui-<menu>-* variables. When it opens the focus
//     moves into it: to the first item when it opened from the keyboard, else to the content
//     itself (no item highlighted). ArrowDown and ArrowUp move between the items (not looping
//     unless `loop`), Home and End (PageUp, PageDown) to the first and last, typing moves to the
//     next item starting with what was typed (a repeated letter cycles; disabled items are
//     skipped), Enter and Space select, Tab does nothing. The pointer resting on an item focuses
//     it (the registry styles focus:bg-accent); leaving it focuses the content. A click on an
//     item selects it, and so does the primary release of the press that opened the menu
//     (press the trigger, drag, release over the item).
//   - Selecting an item calls its on_select (with the Click event; prevent_default keeps the menu
//     open), then a checkbox item's on_checked_change or a radio item's group on_value_change, and
//     closes the whole menu.
//   - Submenus: a sub trigger (role menuitem, aria-haspopup menu, data-state) opens its submenu
//     100 ms after the pointer rests on it, on a click, or with Enter, Space or ArrowRight (the
//     focus then moves to its first item); ArrowLeft closes it and returns the focus to its
//     trigger. While the pointer crosses from the trigger toward the open submenu (the safe
//     triangle: a polygon from where it left to the submenu's near and far edges, for 300 ms),
//     the items it passes over do not take the focus, which would close the submenu. The focus
//     moving out of a submenu (other than to its trigger) closes it; Escape in a submenu closes
//     the whole menu.
//   - DropdownMenu: a trigger (aria-haspopup menu, aria-expanded, aria-controls) that toggles the
//     menu on a primary press (without focusing itself) and opens it with Enter, Space or
//     ArrowDown; modal by default (the page inert, the focus trapped); the focus returns to the
//     trigger when it closes, unless the user pressed outside (non-modal, or a secondary press).
//   - ContextMenu: a trigger area (a span, or its only element child) where a ContextMenu event (a
//     secondary click; the Menu key or Shift+F10 with the focus in it, ui/events.h) opens the menu
//     at the event's position: the content's corner there (side right, align start, 2 px off;
//     flipped and shifted to stay in view); another one while it is open moves it there. Modal by
//     default; the focus returns where it was when the menu opened (not to the trigger area).
//     No touch long press yet (the events carry no pointer type).
//   - Exit animations through presence (data-state="closed" with the registry's animate-out classes).
//
//   DropdownMenu({},
//                DropdownMenuTrigger({}, Button({.variant = ButtonVariant::Outline}, "Open")),
//                DropdownMenuContent({.classes = "w-56", .align = overlay::AnchoredAlign::Start},
//                                    DropdownMenuLabel({}, "My Account"),
//                                    DropdownMenuGroup({},
//                                        DropdownMenuItem({.on_select = ...}, icon("", icons::User), "Profile",
//                                                         DropdownMenuShortcut({}, "Shift+Ctrl+P"))),
//                                    DropdownMenuSeparator({}),
//                                    DropdownMenuSub({},
//                                                    DropdownMenuSubTrigger({}, "Invite users"),
//                                                    DropdownMenuSubContent({}, DropdownMenuItem({}, "Email")))));
//
//   ContextMenu({},
//               ContextMenuTrigger({}, div("p-4", "Actions")->tab_index(0)),
//               ContextMenuContent({},
//                                  ContextMenuItem({.on_select = on_copy}, "Copy")));
//
// Differences: items have no data-highlighted (the registry styles the focus); items take their
// typeahead text from their text.
#include "ui/components/overlay_parts.h"
#include "ui/icons.h"
#include "ui/transient_labels_internal.h"

namespace iw::ui::components {

// ---- inkwell ui class strings

inline constexpr Str kDropdownMenuContent =
    "z-50 max-h-(--ui-dropdown-menu-content-available-height) min-w-[8rem] "
    "origin-(--ui-dropdown-menu-content-transform-origin) overflow-x-hidden overflow-y-auto rounded-none border "
    "border-border bg-popover p-1 text-popover-foreground shadow-lg data-[side=bottom]:slide-in-from-top-2 "
    "data-[side=left]:slide-in-from-right-2 data-[side=right]:slide-in-from-left-2 data-[side=top]:slide-in-from-bottom-2 "
    "data-[state=closed]:animate-out data-[state=closed]:fade-out-0 data-[state=closed]:zoom-out-95 "
    "data-[state=open]:animate-in data-[state=open]:fade-in-0 data-[state=open]:zoom-in-95";
inline constexpr Str kDropdownMenuSubContent =
    "z-50 min-w-[8rem] origin-(--ui-dropdown-menu-content-transform-origin) overflow-hidden rounded-none border "
    "border-border bg-popover p-1 text-popover-foreground shadow-lg data-[side=bottom]:slide-in-from-top-2 "
    "data-[side=left]:slide-in-from-right-2 data-[side=right]:slide-in-from-left-2 data-[side=top]:slide-in-from-bottom-2 "
    "data-[state=closed]:animate-out data-[state=closed]:fade-out-0 data-[state=closed]:zoom-out-95 "
    "data-[state=open]:animate-in data-[state=open]:fade-in-0 data-[state=open]:zoom-in-95";
inline constexpr Str kDropdownMenuItem =
    "group/menu-item relative flex cursor-default items-center gap-2 rounded-none px-2 py-1.5 text-sm outline-hidden select-none "
    "focus:bg-primary/10 focus:text-primary-text data-[disabled]:pointer-events-none "
    "data-[disabled]:opacity-50 data-[inset]:ps-8 data-[variant=destructive]:text-destructive "
    "data-[variant=destructive]:focus:bg-destructive/10 data-[variant=destructive]:focus:text-destructive "
    "[&_svg]:pointer-events-none [&_svg]:shrink-0 [&_svg:not([class*='size-'])]:size-4 "
    "[&_svg:not([class*='text-'])]:text-muted-foreground "
    "not-data-[variant=destructive]:focus:[&_svg:not([class*='text-'])]:text-primary-text "
    "data-[variant=destructive]:*:[svg]:text-destructive!";
inline constexpr Str kDropdownMenuCheckboxItem =
    "group/menu-item relative flex cursor-default items-center gap-2 rounded-none py-1.5 pe-2 ps-8 text-sm outline-hidden select-none "
    "focus:bg-primary/10 focus:text-primary-text data-[disabled]:pointer-events-none "
    "data-[disabled]:opacity-50 [&_svg]:pointer-events-none [&_svg]:shrink-0 [&_svg:not([class*='size-'])]:size-4";
inline constexpr Str kDropdownMenuRadioItem = kDropdownMenuCheckboxItem;
inline constexpr Str kDropdownMenuLabel =
    "px-2 py-0.5 text-[10px] font-semibold uppercase text-foreground data-[inset]:ps-8";
inline constexpr Str kDropdownMenuSubTrigger =
    "group/menu-item flex cursor-default items-center gap-2 rounded-none px-2 py-1.5 text-sm outline-hidden select-none "
    "focus:bg-accent/80 focus:text-accent-foreground data-[inset]:ps-8 "
    "data-[state=open]:bg-accent/80 data-[state=open]:text-accent-foreground [&_svg]:pointer-events-none [&_svg]:shrink-0 "
    "[&_svg:not([class*='size-'])]:size-4 [&_svg:not([class*='text-'])]:text-muted-foreground "
    "focus:[&_svg:not([class*='text-'])]:text-accent-foreground "
    "data-[state=open]:[&_svg:not([class*='text-'])]:text-accent-foreground";
inline constexpr Str kDropdownMenuSubChevron = "ms-auto size-4 rtl:rotate-180";

inline constexpr Str kContextMenuContent =
    "z-50 max-h-(--ui-context-menu-content-available-height) min-w-[8rem] "
    "origin-(--ui-context-menu-content-transform-origin) overflow-x-hidden overflow-y-auto rounded-none border "
    "border-border bg-popover p-1 text-popover-foreground shadow-lg data-[side=bottom]:slide-in-from-top-2 "
    "data-[side=left]:slide-in-from-right-2 data-[side=right]:slide-in-from-left-2 data-[side=top]:slide-in-from-bottom-2 "
    "data-[state=closed]:animate-out data-[state=closed]:fade-out-0 data-[state=closed]:zoom-out-95 "
    "data-[state=open]:animate-in data-[state=open]:fade-in-0 data-[state=open]:zoom-in-95";
inline constexpr Str kContextMenuSubContent =
    "z-50 min-w-[8rem] origin-(--ui-context-menu-content-transform-origin) overflow-hidden rounded-none border "
    "border-border bg-popover p-1 text-popover-foreground shadow-lg data-[side=bottom]:slide-in-from-top-2 "
    "data-[side=left]:slide-in-from-right-2 data-[side=right]:slide-in-from-left-2 data-[side=top]:slide-in-from-bottom-2 "
    "data-[state=closed]:animate-out data-[state=closed]:fade-out-0 data-[state=closed]:zoom-out-95 "
    "data-[state=open]:animate-in data-[state=open]:fade-in-0 data-[state=open]:zoom-in-95";
inline constexpr Str kContextMenuItem = kDropdownMenuItem;
inline constexpr Str kContextMenuCheckboxItem = kDropdownMenuCheckboxItem;
inline constexpr Str kContextMenuRadioItem = kDropdownMenuRadioItem;
inline constexpr Str kContextMenuLabel =
    "px-2 py-0.5 text-[10px] font-semibold uppercase text-foreground data-[inset]:ps-8";
inline constexpr Str kContextMenuSubTrigger =
    "group/menu-item flex cursor-default items-center rounded-none px-2 py-1.5 text-sm outline-hidden select-none "
    "focus:bg-accent/80 focus:text-accent-foreground data-[inset]:ps-8 "
    "data-[state=open]:bg-accent/80 data-[state=open]:text-accent-foreground [&_svg]:pointer-events-none [&_svg]:shrink-0 "
    "[&_svg:not([class*='size-'])]:size-4 [&_svg:not([class*='text-'])]:text-muted-foreground "
    "focus:[&_svg:not([class*='text-'])]:text-accent-foreground "
    "data-[state=open]:[&_svg:not([class*='text-'])]:text-accent-foreground";
inline constexpr Str kContextMenuSubChevron = "ms-auto rtl:rotate-180";

inline constexpr Str kMenuSeparator = "-mx-1 my-1 h-px bg-border";
inline constexpr Str kMenuShortcut =
    "ms-auto text-xs tracking-widest text-muted-foreground "
    "group-[:focus:not([data-variant=destructive])]/menu-item:text-primary-text "
    "group-data-[state=open]/menu-item:text-accent-foreground "
    "group-hover/command-item:text-accent-foreground "
    "group-aria-selected/command-item:text-accent-foreground";
inline constexpr Str kMenuItemIndicator = "pointer-events-none absolute start-2 flex size-3.5 items-center justify-center";

// ---- Props

struct DropdownMenuProps {
  overlay::Controlled<bool> open;  // set: the parent owns the state (the parts call on_open_change only)
  bool default_open = false;
  Fn<void(bool open)> on_open_change;
  bool modal = true;  // the page inert and the focus trapped while it is open
};

// The trigger: the only child when it is an element (asChild), else a button with these classes
// around the children.
struct MenuTriggerProps {
  Str classes;
  bool disabled = false;
};

// The content's callbacks: prevent_default skips what they come before (the focus returning
// when it closes; the menu closing).
struct MenuContentCallbacks {
  Fn<void(Event&)> on_close_auto_focus;
  Fn<void(Event&)> on_escape_key_down;
  Fn<void(Event&)> on_pointer_down_outside;
  Fn<void(Event&)> on_focus_outside;
  Fn<void(Event&)> on_interact_outside;
};

struct MenuContentProps {
  Str classes;
  Side side = SideBottom;
  overlay::AnchoredAlign align = overlay::AnchoredAlign::Center;
  f32 side_offset = 4;
  f32 align_offset = 0;
  bool avoid_collisions = true;
  overlay::Insets collision_padding;
  bool sticky_always = false;
  bool hide_when_detached = false;
  bool loop = false;  // the arrow keys wrap around the items
  MenuContentCallbacks on;
};

struct MenuItemProps {
  Str classes;
  bool inset = false;        // data-inset: indented like the checkbox and radio items
  bool destructive = false;  // the registry's variant="destructive"
  bool disabled = false;
  Fn<void(Event&)> on_select;  // with the Click: prevent_default keeps the menu open
};

struct MenuCheckboxItemProps {
  Str classes;
  bool checked = false;
  bool indeterminate = false;  // aria-checked="mixed"; selecting it checks it
  bool disabled = false;
  Fn<void(bool checked)> on_checked_change;
  Fn<void(Event&)> on_select;
};

struct MenuRadioGroupProps {
  Str classes;
  Str value;  // the checked item's value
  Fn<void(Str value)> on_value_change;  // valid during the call only: copy it to keep it, e.g. [s](Str v) { s.set(String(v)); }
};

struct MenuRadioItemProps {
  Str classes;
  Str value;
  bool disabled = false;
  Fn<void(Event&)> on_select;
};

struct MenuLabelProps {
  Str classes;
  bool inset = false;
};

// Groups, separators and shortcuts.
struct MenuPartProps {
  Str classes;
};

struct MenuSubProps {
  overlay::Controlled<bool> open;
  bool default_open = false;
  Fn<void(bool open)> on_open_change;
};

struct MenuSubTriggerProps {
  Str classes;
  bool inset = false;
  bool disabled = false;
};

struct MenuSubContentProps {  // right of its trigger, align start
  Str classes;
  overlay::AnchoredAlign align = overlay::AnchoredAlign::Start;
  f32 side_offset = 0;
  f32 align_offset = 0;
  bool avoid_collisions = true;
  overlay::Insets collision_padding;
  bool loop = false;
  MenuContentCallbacks on;  // on_close_auto_focus is not called: a submenu never moves the focus back
};

struct ContextMenuProps {
  Fn<void(bool open)> on_open_change;
  bool modal = true;
};

// The trigger: the only child when it is an element (asChild), else a span with these classes
// around the children (the area a right click opens the menu in).
struct ContextMenuTriggerProps {
  Str classes;
  bool disabled = false;
};

// At the pointer: its corner on the given side (right: the content's top-left corner at the
// pointer, 2 px off).
struct ContextMenuContentProps {
  Str classes;
  Side side = SideRight;
  f32 align_offset = 0;
  bool avoid_collisions = true;
  overlay::Insets collision_padding;
  bool loop = false;
  MenuContentCallbacks on;
};

namespace detail {

// A family's classes and data-slot names (the parts its levels render).
struct MenuStyle {
  Str name;  // the --ui-<name>-* variables
  Str sub_content, item, checkbox_item, radio_item, sub_trigger, sub_chevron;
  Str slot_sub_content, slot_item, slot_checkbox_item, slot_radio_item, slot_radio_group, slot_sub_trigger;
};
inline constexpr MenuStyle kDropdownMenuStyle = {
    "dropdown-menu",
    kDropdownMenuSubContent,
    kDropdownMenuItem,
    kDropdownMenuCheckboxItem,
    kDropdownMenuRadioItem,
    kDropdownMenuSubTrigger,
    kDropdownMenuSubChevron,
    "dropdown-menu-sub-content",
    "dropdown-menu-item",
    "dropdown-menu-checkbox-item",
    "dropdown-menu-radio-item",
    "dropdown-menu-radio-group",
    "dropdown-menu-sub-trigger",
};
inline constexpr MenuStyle kContextMenuStyle = {
    "context-menu",
    kContextMenuSubContent,
    kContextMenuItem,
    kContextMenuCheckboxItem,
    kContextMenuRadioItem,
    kContextMenuSubTrigger,
    kContextMenuSubChevron,
    "context-menu-sub-content",
    "context-menu-item",
    "context-menu-checkbox-item",
    "context-menu-radio-item",
    "context-menu-radio-group",
    "context-menu-sub-trigger",
};

// A menu level (a root menu or a submenu) between renders: its handlers and timers reach it
// through a ref.
struct MenuLevel {
  transient_detail::LabelLease<false> label_store;
  Ui* ui = nullptr;
  Document* doc = nullptr;
  const MenuStyle* style = &kDropdownMenuStyle;
  overlay::ControllableSetter<bool> set;
  Ref<MenuLevel> root;      // the root level (itself for the root)
  Ref<MenuLevel> parent;    // the level a submenu opened from (null for the root)
  Ref<Element*> trigger;    // the root's trigger, a submenu's sub trigger
  Ref<Element*> content;    // the content element (its presence ref)
  StateHandle<Rect> context_anchor;  // only the root of a context menu
  GraceArea grace;          // toward this level's open submenu
  TimerId grace_timer;      // ends the grace area
  TimerId open_timer;       // a submenu: opening 100 ms after the pointer rested on its trigger
  f32 last_x = 0;              // the pointer's last x over the content, for its direction
  Side grace_side = SideRight;
  Side pointer_dir = SideRight;
  bool open = false;
  bool modal = true;
  bool sub = false;
  bool interacted_outside = false;  // the user pressed outside: the focus stays where it went
  // The root: the press (Event::press) on the trigger that opened it, whose release on an item
  // selects the item (0: none). Another contact's release leaves it alone.
  u32 drag_press = 0;
  // The root: the press (Event::press) of a trigger press that is opening it but waits for its
  // pointer cancel handlers (0: none). Label-only renders keep it; an open-state change, a new
  // value or a key that toggles it cancel it here, the rest ends the press's activation
  // (press_active: its release, a newer press, a cancel, Escape, a disabled or inert trigger).
  u32 pending_press = 0;
  bool trigger_disabled = false;  // a submenu: its sub trigger is disabled (it does not open)
};

// The nearest menu level (what its trigger and content belong to).
struct MenuContext {
  Ref<MenuLevel> level;
  Str content_id, trigger_id;
  bool open = false;
  bool operator==(const MenuContext& o) const {
    return level.index == o.level.index && level.gen == o.level.gen && content_id == o.content_id &&
           trigger_id == o.trigger_id && open == o.open;
  }
};
inline const Context<MenuContext> kMenuContext{};

// The content the items below are in.
struct MenuContentContext {
  Ref<MenuLevel> level;
  bool operator==(const MenuContentContext& o) const { return level.index == o.level.index && level.gen == o.level.gen; }
};
inline const Context<MenuContentContext> kMenuContentContext{};

struct MenuRadioContext {
  Str value;
  Ref<Fn<void(Str)>> on_value_change;
  bool operator==(const MenuRadioContext& o) const {
    return value == o.value && on_value_change.index == o.on_value_change.index &&
           on_value_change.gen == o.on_value_change.gen;
  }
};
inline const Context<MenuRadioContext> kMenuRadioContext{};

inline const MenuStyle& menu_style(const MenuLevel* l) { return l ? *l->style : kDropdownMenuStyle; }

inline void menu_clear(MenuLevel* l, TimerId* t) {
  if (t->index && l->ui) l->ui->clear_timer(*t);
  *t = {};
}

// A level of a menu: the root's (parent null) or a submenu's. Its timers stop when it unmounts.
inline Ref<MenuLevel> use_menu_level(const MenuStyle* style, overlay::Controllable<bool> open, Ref<Element*> trigger,
                                     Ref<MenuLevel> parent, bool modal) {
  Ref<MenuLevel> r = use_ref(MenuLevel{});
  use_effect([r] {
    return [r] {
      if (MenuLevel* l = r.ptr()) {
        menu_clear(l, &l->open_timer);
        menu_clear(l, &l->grace_timer);
      }
    };
  });
  if (MenuLevel* l = r.ptr()) {
    l->ui = &current_ui();
    l->doc = document();
    const MenuLevel* p = parent.ptr();
    l->style = p ? p->style : style;
    l->set = open.set;
    l->root = p ? p->root : r;
    l->parent = parent;
    if (trigger.index) l->trigger = trigger;  // ContextMenuTrigger supplies the cloned child's ref
    if (l->open != open.value) l->pending_press = 0;
    l->open = open.value;
    l->modal = !p && modal;
    l->sub = p != nullptr;
    if (!l->open) l->drag_press = 0;
  }
  return r;
}

inline bool menu_toggle_press(const Event& e) {
  return e.button == platform::MouseButton::Left && !(e.mods & platform::ModCtrl);
}

// The whole menu closes (the reference's rootContext.onClose).
inline void menu_close_all(MenuLevel* l) {
  if (MenuLevel* r = l ? l->root.ptr() : nullptr) r->set(false);
}

// The first enabled item of a content (tree order), or null.
inline Element* menu_first_item(Element* content, bool listbox = false) {
  Element* fallback = nullptr;
  for (Element* el = content ? content->first : nullptr; el;) {
    const Attr* role = find_attr(el, "role");
    bool item = role && (listbox ? role->value == "option" :
                         role->value == "menuitem" || role->value == "menuitemcheckbox" || role->value == "menuitemradio");
    if (item && !find_attr(el, "data-disabled") && is_focusable(el)) {
      const Attr* selected = listbox ? find_attr(el, "aria-selected") : nullptr;
      if (!listbox || (selected && selected->value == "true")) return el;
      if (!fallback) fallback = el;
    }
    if (el->first) {
      el = el->first;
      continue;
    }
    while (el && el != content && !el->next) el = el->parent;
    if (!el || el == content) break;
    el = el->next;
  }
  return fallback;
}

// Whether the pointer moves toward the open submenu through its grace area (the reference's
// isPointerMovingToSubmenu). The items see a move before the content records its direction.
inline bool menu_moving_to_sub(const MenuLevel* l, const Event& e) {
  if (!l->grace.active) return false;
  Side dir = e.pos.x == l->last_x ? l->pointer_dir : e.pos.x > l->last_x ? SideRight : SideLeft;
  return dir == l->grace_side && grace_contains(l->grace, e.pos);
}

// Whether a level and every level it opened from are open. A submenu still open under a closing
// parent is on its way out with it.
inline bool menu_live(const MenuLevel* l) {
  for (; l; l = l->parent.ptr())
    if (!l->open) return false;
  return true;
}

// The pointer entered an item: it takes the focus unless the menu is closing or the pointer is on
// its way to a submenu (prevented).
inline void menu_item_enter(MenuLevel* l, Event& e) {
  if (!menu_live(l) || menu_moving_to_sub(l, e)) e.prevent_default();
}

// A submenu may open now: its sub trigger is enabled and the menu it is in is open.
inline bool menu_sub_can_open(const MenuLevel* l) { return !l->trigger_disabled && menu_live(l->parent.ptr()); }

// The pointer left an item: the content takes the focus back (no item highlighted).
inline void menu_item_leave(MenuLevel* l, Event& e) {
  if (!menu_live(l) || menu_moving_to_sub(l, e)) return;
  if (Element* c = l->content.get(); c && l->doc->focus != c) focus(l->doc, c, false);
}

// ---- Content

struct MenuContentArgs {
  Str classes, slot;
  Str portal_slot;  // the root's portal (a submenu's portal is the default)
  overlay::AnchoredProps anchored;
  Ref<Element*> return_focus;  // a root's focus on closing (empty: what had it when it opened)
  bool loop = false;
  bool trigger_toggles = false;  // a press on the trigger toggles the menu: it is not a press outside
  MenuContentCallbacks on;
  bool listbox = false;
  void (*place_on_open)(Document*, Element*, Element*, Element*) = nullptr;
};

inline bool menu_contains_label(const Element* el) {
  const auto* c = context_at(el, kMenuContentContext);
  const MenuLevel* level = c ? c->level.ptr() : nullptr;
  // Context crosses portals. A separate portal rendered by a menu item is not its popup's DOM.
  return level && overlay_within(level->content.get(), el);
}

// Opt in at the mounted root, not on each open. Rendering alone never creates paint state.
inline void menu_mount_root(Ref<MenuLevel> level) {
  if (MenuLevel* l = level.ptr()) l->label_store.bind(document(), menu_contains_label);
}

struct MenuAnchoredProps {
  overlay::AnchoredProps placement;
  Ref<Element*> root;
  bool place_on_open = false;  // MenuContentArgs::place_on_open positions the content itself
};

inline Node* MenuAnchoredContent(const MenuAnchoredProps& p) {
  // This component survives the exit animation. The tree notifies the runtime about
  // all its descendants before destroying the hook (and clearing the content ref).
  auto mounted = use_ref(transient_detail::LabelLease<true>{});
  if (auto* scope = mounted.ptr()) scope->bind(document(), menu_contains_label, p.root);
  if (p.place_on_open) return div("fixed top-0 left-0 min-w-max", children());
  // A plain call, not overlay::AnchoredContent(...): that one mounts a component without this one's children.
  return overlay::detail::AnchoredContent(p.placement);
}

// A menu level's content: presence, a dismissable layer, a focus scope, the placement and the keys.
inline Node* menu_content(const MenuContentArgs& a) {
  using platform::Key;
  const MenuContext& c = use_context(kMenuContext);
  Ref<MenuLevel> r = c.level;
  MenuLevel* lv = r.ptr();
  PresenceState pr = use_presence(c.open);
  if (lv) lv->content = pr.ref;
  Ref<MenuContentCallbacks> on = use_ref(MenuContentCallbacks{});
  if (MenuContentCallbacks* cb = on.ptr()) *cb = a.on;
  bool sub = lv && lv->sub, modal = lv && lv->modal;
  overlay::Layer* layer = overlay::use_dismissable_layer(
      pr.ref,
      {.open = pr.open,
       .modal = modal,
       .on_escape_key_down =
           [on, r](Event& e) {
             if (MenuContentCallbacks* cb = on.ptr()) call_handler(cb->on_escape_key_down, e);
             MenuLevel* l = r.ptr();
             if (l && l->sub && !e.prevented) {  // the whole menu closes
               menu_close_all(l);
               e.prevent_default();
             }
           },
       .on_pointer_down_outside =
           [on](Event& e) {
             if (MenuContentCallbacks* cb = on.ptr()) call_handler(cb->on_pointer_down_outside, e);
           },
       .on_focus_outside =
           [on, r](Event& e) {
             if (MenuContentCallbacks* cb = on.ptr()) call_handler(cb->on_focus_outside, e);
             MenuLevel* l = r.ptr();
             if (!l) return;
             if (l->modal) e.prevent_default();  // the focus is trapped: nothing to dismiss for
             else if (l->sub && !e.prevented && e.target != l->trigger.get()) l->set(false);
           },
       .on_interact_outside =
           [on, r, toggles = a.trigger_toggles](Event& e) {
             if (MenuContentCallbacks* cb = on.ptr()) call_handler(cb->on_interact_outside, e);
             MenuLevel* l = r.ptr();
             if (!l || l->sub) return;
             if (l->context_anchor.index && l->modal && !e.target && !e.prevented &&
                 e.type == EventType::PointerDown && e.button == platform::MouseButton::Right) {
               // An inert owner receives no input. Only the active layer examines the unfiltered
               // hit, and only to move its own menu without dismissing or focusing the page.
               Element* owner = l->trigger.get();
               if (owner && !find_attr(owner, "data-disabled") && overlay_within(owner, hit_test(l->doc, e.pos).el)) {
                 l->context_anchor.set({e.pos.x, e.pos.y, e.pos.x, e.pos.y});
                 e.prevent_default();
                 return;
               }
             }
             if (!e.prevented && (!l->modal || (e.type == EventType::PointerDown && secondary_press(e))))
               l->interacted_outside = true;
             if (toggles && menu_toggle_press(e) && overlay_within(l->trigger.get(), e.target))
               e.prevent_default();  // the trigger owns the toggle and focus from that press
           },
       // Submenus close on the focus leaving, not on presses outside (the reference gives them no onDismiss).
       .on_dismiss =
           [r] {
             if (MenuLevel* l = r.ptr(); l && !l->sub) l->set(false);
           }});
  overlay::use_focus_scope(
      pr.ref,
      {.active = pr.open,
       .trapped = modal,
       .return_focus = !sub ? a.return_focus : Ref<Element*>{},
       // The content takes the focus, or its first item when it opened from the keyboard (the
       // reference's entry focus); a submenu opened by the pointer leaves it on its trigger.
       .on_mount_auto_focus =
           [r, listbox = a.listbox, place = a.place_on_open](Event& e) {
             e.prevent_default();
             MenuLevel* l = r.ptr();
             Element* content = l ? l->content.get() : nullptr;
             if (!content) return;
             bool keyboard = last_input_keyboard(l->doc);
             if (l->sub && !keyboard) return;
             Element* first = keyboard || listbox ? menu_first_item(content, listbox) : nullptr;
             if (first && listbox && scroll_into_view(first)) {
               if (!(l = r.ptr()) || !l->open || !(content = l->content.get())) return;
               first = menu_first_item(content, true);
             }
             if (place) {
               place(l->doc, l->trigger.get(), content, first);
               if (!(l = r.ptr()) || !l->open || !(content = l->content.get())) return;
               first = menu_first_item(content, true);
             }
             focus(l->doc, first ? first : content, keyboard && first);
           },
       .on_unmount_auto_focus =
           [on, r](Event& e) {
             MenuLevel* l = r.ptr();
             if (!l || l->sub) {
               e.prevent_default();  // the parent menu's item or its trigger has it
               return;
             }
             if (MenuContentCallbacks* cb = on.ptr()) call_handler(cb->on_close_auto_focus, e);
             if (!(l = r.ptr())) return;
             if (!e.prevented && l->interacted_outside) e.prevent_default();
             l->interacted_outside = false;
           }});
  if (!pr.mounted) return nullptr;
  if (lv) lv->label_store.bind(document(), menu_contains_label);
  bool loop = a.loop;
  Node* content = div(a.classes, children())
                      ->ref(pr.ref)
                      ->tab_index(-1)
                      ->role(a.listbox ? Str("listbox") : Str("menu"))
                      ->aria("orientation", "vertical")
                      ->data("state", overlay::data_state(pr.open))
                      ->data("slot", a.slot)
                      ->on(EventType::KeyDown,
                           [r, loop, listbox = a.listbox](Event& e) {
                             MenuLevel* l = r.ptr();
                             if (!l) return;
                             if (e.key == Key::Tab) {  // menus are not navigated with Tab
                               e.prevent_default();
                               return;
                             }
                             // Closes the submenu, back to its trigger (right to left: ArrowRight).
                             if (l->sub && e.key == (ui::detail::is_rtl(e.current) ? Key::Right : Key::Left)) {
                               e.prevent_default();
                               if (Element* t = l->trigger.get()) focus(l->doc, t, true);
                               if ((l = r.ptr())) l->set(false);
                               return;
                             }
                             overlay::menu_key(l->doc, e.current, e, l->ui->now(), {.role = listbox ? Str("option") : Str(), .loop = loop});
                           })
                      ->on(EventType::Text,
                           [r, loop, listbox = a.listbox](Event& e) {
                             if (MenuLevel* l = r.ptr())
                               overlay::menu_key(l->doc, e.current, e, l->ui->now(), {.role = listbox ? Str("option") : Str(), .loop = loop});
                           })
                      // The pointer's horizontal direction (toward a submenu or away).
                      ->on(EventType::PointerMove,
                           [r](Event& e) {
                             MenuLevel* l = r.ptr();
                             if (!l || e.pos.x == l->last_x) return;
                             l->pointer_dir = e.pos.x > l->last_x ? SideRight : SideLeft;
                             l->last_x = e.pos.x;
                           });
  if (c.content_id.len()) content->attr("id", c.content_id);
  if (c.trigger_id.len()) content->aria("labelledby", c.trigger_id);
  return overlay::Portal({.open = pr.open, .slot = a.portal_slot},
                         overlay::layer_scope(layer,
                                              provide(kMenuContentContext, MenuContentContext{r},
                                                         component(MenuAnchoredContent, MenuAnchoredProps{a.anchored, pr.ref, a.place_on_open != nullptr},
                                                              content))));
}

// ---- Items

// Editable lists rove the enabled items in their model rather than moving focus off the input.
inline i32 menu_editable_destination(Event& e, i32 cur, i32 n) {
  if (e.prevented || e.mods || e.key == platform::Key::PageUp || e.key == platform::Key::PageDown) return -2;
  i32 next = overlay_detail::menu_destination(e.key, cur, n, false, true);
  if (next != -2) e.prevent_default();
  return next;
}

// Accept belongs to the editable palette even when no option can be activated.
inline bool menu_editable_accept(Event& e) {
  using platform::Key;
  if (e.prevented || e.type != EventType::KeyDown || e.mods || (e.key != Key::Enter && e.key != Key::KpEnter))
    return false;
  e.prevent_default();
  return true;
}

enum class MenuItemType : u8 { Item, Checkbox, Radio };

// What an item does when selected, before the menu closes (in a ref: the handlers stay the same
// across renders).
struct MenuSelect {
  Fn<void(Event&)> on_select;
  Fn<void(bool)> on_checked_change;
  Ref<Fn<void(Str)>> radio;
  Str value;
  bool checked_next = false;
  MenuItemType type = MenuItemType::Item;
};

// The handlers every item has (the reference's MenuItem and MenuItemImpl). Call it once per item
// component (it has a hook).
inline Node* menu_item_node(Node* n, Ref<MenuLevel> r, bool disabled, const MenuSelect& select,
                            Ref<V2> select_press = {}) {
  Ref<MenuSelect> s = use_ref(MenuSelect{});
  if (MenuSelect* m = s.ptr()) *m = select;
  n->tab_index(-1);
  if (disabled) n->data("disabled", Str())->aria("disabled", "true");
  return n
      ->on(EventType::Click,
           [r, s, disabled, option = select_press.index != 0](Event& e) {
             if (disabled) return;
             if (option) {
               MenuLevel* l = r.ptr();
               MenuSelect* m = s.ptr();
               if (!l || !l->open || !m) return;
               auto notify = m->on_select;
               menu_close_all(l);  // the old choice must not close a popup reopened by notify
               if (notify) notify(e);
               return;
             }
             if (MenuSelect* m = s.ptr(); m && m->on_select) {
               auto notify = m->on_select;
               notify(e);
             }
             if (MenuSelect* m = s.ptr(); m && m->type == MenuItemType::Checkbox && m->on_checked_change) {
               auto notify = m->on_checked_change;
               bool next = m->checked_next;
               notify(next);
             }
             if (MenuSelect* m = s.ptr(); m && m->type == MenuItemType::Radio) {
               if (Fn<void(Str)>* f = m->radio.ptr(); f && *f) {
                 auto notify = *f;
                 Str val = m->value;
                 ArenaScope scope(scratch());
                 if (val.len()) {
                   char* copy = arena_array<char>(scratch(), val.len());
                   memcpy(copy, val.ptr, val.len());
                   val = {copy, val.len()};
                 }
                 notify(val);
               }
             }
             MenuLevel* l = r.ptr();
             if (!e.prevented) menu_close_all(l);
           })
      // The primary release of the press that opened the menu (on the trigger), dragged here, selects
      // it; another contact's release (a second finger tapping an item) leaves that press alone.
      ->on(EventType::PointerUp,
           [r, select_press](Event& e) {
             using platform::MouseButton;
             MenuLevel* l = r.ptr();
             MenuLevel* root = l ? l->root.ptr() : nullptr;
             if (!root || !root->drag_press || e.button != MouseButton::Left || !menu_live(l)) return;
             if (e.press != root->drag_press) return;
             root->drag_press = 0;
             if (select_press.index && e.pos == select_press.get()) return;
             e.click_release_target = true;
           })
      ->on(EventType::PointerMove,
           [r, disabled](Event& e) {
             MenuLevel* l = r.ptr();
             if (!l) return;
             if (disabled) {
               menu_item_leave(l, e);
               return;
             }
             menu_item_enter(l, e);
             if (!e.prevented && l->doc->focus != e.current) focus(l->doc, e.current, false);
           })
      ->on(EventType::PointerLeave, [r](Event& e) {
        if (MenuLevel* l = r.ptr()) menu_item_leave(l, e);
      });
}

inline Node* menu_indicator(bool shown, Str state, Node* icon) {
  return el(Tag::Span, kMenuItemIndicator,
               shown ? el(Tag::Span, "flex items-center justify-center", icon)->data("state", state) : nullptr);
}


}  // namespace detail

// ---- Parts shared by the menu families (they take the classes of the menu they are in)

namespace detail {

// An item: the children are its icon, label and shortcut.
inline Node* MenuItem(const MenuItemProps& p) {
  const detail::MenuContentContext& cc = use_context(detail::kMenuContentContext);
  const detail::MenuStyle& st = detail::menu_style(cc.level.ptr());
  Node* n = div(detail::merge(st.item, p.classes), children())
                ->role("menuitem")
                ->data("slot", st.slot_item)
                ->data("variant", p.destructive ? Str("destructive") : Str("default"));
  if (p.inset) n->data("inset", "true");
  return detail::menu_item_node(n, cc.level, p.disabled, {.on_select = p.on_select});
}

// A checkbox item: a dash when mixed, a check when checked.
inline Node* MenuCheckboxItem(const MenuCheckboxItemProps& p) {
  const detail::MenuContentContext& cc = use_context(detail::kMenuContentContext);
  const detail::MenuStyle& st = detail::menu_style(cc.level.ptr());
  Str state = p.indeterminate ? Str("indeterminate") : p.checked ? Str("checked") : Str("unchecked");
  Node* n = div(detail::merge(st.checkbox_item, p.classes),
                   detail::menu_indicator(p.checked || p.indeterminate, state,
                                          icon("size-4 text-primary-text", p.indeterminate ? icons::Minus : icons::Check)),
                   children())
                ->role("menuitemcheckbox")
                ->aria("checked", p.indeterminate ? Str("mixed") : p.checked ? Str("true") : Str("false"))
                ->data("state", state)
                ->data("slot", st.slot_checkbox_item);
  return detail::menu_item_node(n, cc.level, p.disabled,
                                {.on_select = p.on_select,
                                 .on_checked_change = p.on_checked_change,
                                 .checked_next = p.indeterminate || !p.checked,
                                 .type = detail::MenuItemType::Checkbox});
}

// A radio group: the radio items below share its value.
inline Node* MenuRadioGroup(const MenuRadioGroupProps& p) {
  const detail::MenuContentContext& cc = use_context(detail::kMenuContentContext);
  const detail::MenuStyle& st = detail::menu_style(cc.level.ptr());
  Ref<Fn<void(Str)>> on_change = use_ref<Fn<void(Str)>>(nullptr);
  on_change.set(p.on_value_change);
  return provide(detail::kMenuRadioContext, detail::MenuRadioContext{str(p.value), on_change},
                    div(p.classes, children())->role("group")->data("slot", st.slot_radio_group));
}

// A radio item: a dot when its value is the group's.
inline Node* MenuRadioItem(const MenuRadioItemProps& p) {
  const detail::MenuContentContext& cc = use_context(detail::kMenuContentContext);
  const detail::MenuRadioContext& g = use_context(detail::kMenuRadioContext);
  const detail::MenuStyle& st = detail::menu_style(cc.level.ptr());
  bool checked = g.value == p.value;
  Str state = checked ? Str("checked") : Str("unchecked");
  Node* n = div(detail::merge(st.radio_item, p.classes),
                   detail::menu_indicator(checked, state, icon("size-2 fill-current text-primary-text", icons::Circle)), children())
                ->role("menuitemradio")
                ->aria("checked", checked ? Str("true") : Str("false"))
                ->data("state", state)
                ->data("slot", st.slot_radio_item);
  return detail::menu_item_node(
      n, cc.level, p.disabled,
      {.on_select = p.on_select, .radio = g.on_value_change, .value = str(p.value), .type = detail::MenuItemType::Radio});
}

// A submenu (its children: a sub trigger and a sub content). It closes with its parent menu.
inline Node* MenuSub(const MenuSubProps& p) {
  const detail::MenuContext& pc = use_context(detail::kMenuContext);
  overlay::Controllable<bool> open = overlay::use_controllable_state(p.open, p.default_open, p.on_open_change);
  Ref<Element*> trigger = use_ref<Element*>(nullptr);
  Str content_id = use_id(), trigger_id = use_id();
  Ref<detail::MenuLevel> r = detail::use_menu_level(&detail::kDropdownMenuStyle, open, trigger, pc.level, false);
  overlay::ControllableSetter<bool> set = open.set;
  use_effect(
      [set, parent_open = pc.open] {
        if (!parent_open) set(false);
      },
      pc.open);
  return provide(detail::kMenuContext, detail::MenuContext{r, content_id, trigger_id, open.value}, children());
}

// A sub trigger: the item opening its submenu, with a chevron.
inline Node* MenuSubTrigger(const MenuSubTriggerProps& p) {
  using platform::Key;
  const detail::MenuContext& c = use_context(detail::kMenuContext);
  const detail::MenuContentContext& cc = use_context(detail::kMenuContentContext);
  Ref<MenuLevel> sub = c.level, in = cc.level;
  MenuLevel* s = sub.ptr();
  const detail::MenuStyle& st = detail::menu_style(s);
  Node* n = div(detail::merge(st.sub_trigger, p.classes), children(), icon(st.sub_chevron, icons::ChevronRight))
                ->role("menuitem")
                ->tab_index(-1)
                ->attr("id", c.trigger_id)
                ->aria("haspopup", "menu")
                ->aria("expanded", c.open ? Str("true") : Str("false"))
                ->data("state", overlay::data_state(c.open))
                ->data("slot", st.slot_sub_trigger);
  if (c.open) n->aria("controls", c.content_id);
  if (p.inset) n->data("inset", "true");
  if (p.disabled) n->data("disabled", Str())->aria("disabled", "true");
  if (s) {
    n->ref(s->trigger);
    s->trigger_disabled = p.disabled;
  }
  // Disabled while its hover delay runs: the pending open is dropped.
  use_effect(
      [sub, disabled = p.disabled] {
        if (MenuLevel* l = sub.ptr(); l && disabled) detail::menu_clear(l, &l->open_timer);
      },
      p.disabled);
  return n
      ->on(EventType::Click,
           [sub, disabled = p.disabled](Event& e) {
             MenuLevel* l = sub.ptr();
             if (!l || disabled || e.prevented) return;
             if (l->doc->focus != e.current) focus(l->doc, e.current, last_input_keyboard(l->doc));
             if ((l = sub.ptr()) && !l->open && detail::menu_sub_can_open(l)) l->set(true);
           })
      ->on(EventType::PointerMove,
           [sub, in, disabled = p.disabled](Event& e) {
             MenuLevel* l = in.ptr();
             MenuLevel* sl = sub.ptr();
             if (!l || !sl) return;
             if (disabled) {
               detail::menu_item_leave(l, e);
               return;
             }
             detail::menu_item_enter(l, e);
             if (e.prevented) return;
             if (!sl->open && !sl->open_timer.index) {
               l->grace.active = false;
               sl->open_timer = sl->ui->set_timeout(
                   [sub] {
                     if (MenuLevel* t = sub.ptr()) {
                       t->open_timer = {};
                       if (detail::menu_sub_can_open(t)) t->set(true);
                     }
                   },
                   100);
             }
             if (l->doc->focus != e.current) focus(l->doc, e.current, false);
           })
      ->on(EventType::PointerLeave,
           [sub, in](Event& e) {
             MenuLevel* l = in.ptr();
             MenuLevel* sl = sub.ptr();
             if (!l || !sl) return;
             detail::menu_clear(sl, &sl->open_timer);
             Element* content = sl->content.get();
             if (content && sl->open) {
               // The safe triangle: from where the pointer left toward the submenu's near and far edges.
               Rect rc = element_box(content, l->doc).border;
               const Attr* side = find_attr(content, "data-side");
               bool right = !side || side->value == "right";
               f32 bleed = right ? -5.0f : 5.0f, near_x = right ? rc.x0 : rc.x1, far_x = right ? rc.x1 : rc.x0;
               detail::GraceArea& g = l->grace;
               g.points[0] = {e.pos.x + bleed, e.pos.y};
               g.points[1] = {near_x, rc.y0};
               g.points[2] = {far_x, rc.y0};
               g.points[3] = {far_x, rc.y1};
               g.points[4] = {near_x, rc.y1};
               g.count = 5;
               g.active = true;
               l->grace_side = right ? SideRight : SideLeft;
               detail::menu_clear(l, &l->grace_timer);
               l->grace_timer = l->ui->set_timeout(
                   [in] {
                     if (MenuLevel* t = in.ptr()) {
                       t->grace.active = false;
                       t->grace_timer = {};
                     }
                   },
                   300);
             } else {
               if (detail::menu_moving_to_sub(l, e)) return;
               l->grace.active = false;
             }
             detail::menu_item_leave(l, e);
           })
      ->on(EventType::KeyDown, [sub, disabled = p.disabled](Event& e) {
        MenuLevel* l = sub.ptr();
        if (!l || disabled || e.target != e.current) return;
        Key open = ui::detail::is_rtl(e.current) ? Key::Left : Key::Right;  // toward the submenu's side
        if (e.key != Key::Enter && e.key != Key::Space && e.key != open) return;
        e.prevent_default();
        // Open already (the pointer opened it): the focus moves in now; else its content takes it as it mounts.
        if (Element* content = l->content.get(); content && l->open) {
          Element* first = detail::menu_first_item(content);
          focus(l->doc, first ? first : content, true);
        } else if (detail::menu_sub_can_open(l)) {
          l->set(true);
        }
      });
}

// A sub content: the submenu, right of its trigger (left of it in right to left menus).
inline Node* MenuSubContent(const MenuSubContentProps& p) {
  const detail::MenuContext& c = use_context(detail::kMenuContext);
  u8 provided = use_context(kDirectionContext);
  detail::MenuLevel* l = c.level.ptr();
  Element* trigger = l ? l->trigger.get() : nullptr;
  bool rtl = trigger ? ui::detail::is_rtl(trigger) : provided == 1 + (u8)Direction::Rtl;
  const detail::MenuStyle& st = detail::menu_style(l);
  return detail::menu_content({.classes = detail::merge(st.sub_content, p.classes),
                                   .slot = st.slot_sub_content,
                                   .anchored = {.anchor = l ? l->trigger : Ref<Element*>{},
                                                .side = rtl ? SideLeft : SideRight,
                                                .align = p.align,
                                                .side_offset = p.side_offset,
                                                .align_offset = p.align_offset,
                                                .avoid_collisions = p.avoid_collisions,
                                                .collision_padding = p.collision_padding,
                                                .name = st.name},
                                   .loop = p.loop,
                                   .on = p.on});
}

}  // namespace detail

inline constexpr LibraryComponent<detail::MenuItem> MenuItem{};
inline constexpr LibraryComponent<detail::MenuCheckboxItem> MenuCheckboxItem{};
inline constexpr LibraryComponent<detail::MenuRadioGroup> MenuRadioGroup{};
inline constexpr LibraryComponent<detail::MenuRadioItem> MenuRadioItem{};
inline constexpr LibraryComponent<detail::MenuSub> MenuSub{};
inline constexpr LibraryComponent<detail::MenuSubTrigger> MenuSubTrigger{};
inline constexpr LibraryComponent<detail::MenuSubContent> MenuSubContent{};

// ---- DropdownMenu

namespace detail {

inline Node* DropdownMenu(const DropdownMenuProps& p) {
  overlay::Controllable<bool> open = overlay::use_controllable_state(p.open, p.default_open, p.on_open_change);
  Ref<Element*> trigger = use_ref<Element*>(nullptr);
  Str content_id = use_id(), trigger_id = use_id();
  Ref<detail::MenuLevel> r = detail::use_menu_level(&detail::kDropdownMenuStyle, open, trigger, {}, p.modal);
  detail::menu_mount_root(r);
  return provide(detail::kMenuContext, detail::MenuContext{r, content_id, trigger_id, open.value}, children());
}

// Whether a press on the trigger could still activate it: like pointer dispatch, no disabled
// ancestor and nothing inert (the inert attribute, or behind a modal layer).
inline bool menu_trigger_live(const Document* doc, const Element* t) {
  for (const Element* p = t; p; p = p->parent)
    if (p->state & StateDisabled) return false;
  return !is_inert(doc, t);
}

inline Node* menu_trigger(Node* n, bool disabled, Ref<V2> select_press = {}) {
  using detail::MenuLevel;
  using platform::Key;
  const detail::MenuContext& c = use_context(detail::kMenuContext);
  Ref<MenuLevel> r = c.level;
  bool listbox = select_press.index != 0;
  n->attr("id", c.trigger_id)
                ->aria("haspopup", listbox ? Str("listbox") : Str("menu"))
                ->aria("expanded", c.open ? Str("true") : Str("false"))
                ->data("state", overlay::data_state(c.open));
  if (MenuLevel* l = r.ptr()) n->ref(l->trigger);
  if (c.open) n->aria("controls", c.content_id);
  if (disabled) n->data("disabled", Str())->disabled();
  return n
      ->on(EventType::PointerDown,
           [r, disabled, select_press](Event& e) {
             MenuLevel* l = r.ptr();
             if (!l || disabled || !detail::menu_toggle_press(e)) return;
             Document* doc = l->doc;
             u32 press = e.press;
             // A press its earlier handlers released, cancelled, replaced or disabled touches
             // nothing: not the menu, not the capture (a newer press may own it).
             if (!press_active(doc, press)) return;
             bool open = l->open;
             l->drag_press = 0;
             l->pending_press = 0;
             if (!open) {
               if (!e.current || l->trigger.get() != e.current || !menu_trigger_live(doc, e.current)) return;
               e.prevent_default();  // the content takes the focus, not the trigger
               l->pending_press = press;
               // The moves and the release reach the items (press, drag to an item, release selects).
               release_pointer_capture(doc, e.pointer.id);  // this contact's only
               // PointerCancel can remove, replace or disable the trigger, open or close the level,
               // change its value, end or replace the press, or just render it closed again (which
               // keeps the activation).
               l = r.ptr();
               if (!l || !press_active(doc, press) || l->pending_press != press) return;
               l->pending_press = 0;
               if (l->open || !e.current || l->trigger.get() != e.current || !menu_trigger_live(doc, e.current)) return;
               if (select_press.index) select_press.set(e.pos);
               l->drag_press = press;  // only a press that still opens the menu selects on its release
             }
             l->set(!open);  // last: its handlers may start something else (another capture, another menu)
           })
      ->on(EventType::KeyDown, [r, disabled, listbox](Event& e) {
        MenuLevel* l = r.ptr();
        if (!l || disabled) return;
        if (listbox && (e.prevented || (e.mods & (platform::ModAlt | platform::ModCtrl | platform::ModSuper)))) return;
        bool open = true;
        if (e.key == Key::Enter || e.key == Key::Space) open = !l->open;
        else if (e.key != Key::Down && !(listbox && e.key == Key::Up)) return;
        e.prevent_default();
        l->pending_press = 0;
        l->drag_press = 0;  // a held pointer does not select in a menu the keyboard toggled
        l->set(open);
      });
}

// The trigger: toggles the menu on a primary press, opens it with Enter, Space or ArrowDown.
inline Node* DropdownMenuTrigger(const MenuTriggerProps& p) {
  return detail::menu_trigger(detail::trigger_node(p.classes, "dropdown-menu-trigger"), p.disabled);
}

inline Node* DropdownMenuContent(const MenuContentProps& p) {
  const detail::MenuContext& c = use_context(detail::kMenuContext);
  detail::MenuLevel* l = c.level.ptr();
  return detail::menu_content({.classes = detail::merge(kDropdownMenuContent, p.classes),
                                   .slot = "dropdown-menu-content",
                                   .portal_slot = "dropdown-menu-portal",
                                   .anchored = {.anchor = l ? l->trigger : Ref<Element*>{},
                                                .side = p.side,
                                                .align = p.align,
                                                .side_offset = p.side_offset,
                                                .align_offset = p.align_offset,
                                                .avoid_collisions = p.avoid_collisions,
                                                .collision_padding = p.collision_padding,
                                                .sticky_always = p.sticky_always,
                                                .hide_when_detached = p.hide_when_detached,
                                                .name = "dropdown-menu"},
                                   .return_focus = l ? l->trigger : Ref<Element*>{},
                                   .loop = p.loop,
                                   .trigger_toggles = true,
                                   .on = p.on});
}

inline Node* DropdownMenuItem(const MenuItemProps& p) { return detail::MenuItem(p); }
inline Node* DropdownMenuCheckboxItem(const MenuCheckboxItemProps& p) { return detail::MenuCheckboxItem(p); }
inline Node* DropdownMenuRadioGroup(const MenuRadioGroupProps& p) { return detail::MenuRadioGroup(p); }
inline Node* DropdownMenuRadioItem(const MenuRadioItemProps& p) { return detail::MenuRadioItem(p); }
inline Node* DropdownMenuSub(const MenuSubProps& p) { return detail::MenuSub(p); }
inline Node* DropdownMenuSubTrigger(const MenuSubTriggerProps& p) { return detail::MenuSubTrigger(p); }
inline Node* DropdownMenuSubContent(const MenuSubContentProps& p) { return detail::MenuSubContent(p); }

}  // namespace detail

inline constexpr LibraryComponent<detail::DropdownMenu> DropdownMenu{};
inline constexpr LibraryComponent<detail::DropdownMenuTrigger> DropdownMenuTrigger{};
inline constexpr LibraryComponent<detail::DropdownMenuContent> DropdownMenuContent{};
inline constexpr LibraryComponent<detail::DropdownMenuItem> DropdownMenuItem{};
inline constexpr LibraryComponent<detail::DropdownMenuCheckboxItem> DropdownMenuCheckboxItem{};
inline constexpr LibraryComponent<detail::DropdownMenuRadioGroup> DropdownMenuRadioGroup{};
inline constexpr LibraryComponent<detail::DropdownMenuRadioItem> DropdownMenuRadioItem{};
inline constexpr LibraryComponent<detail::DropdownMenuSub> DropdownMenuSub{};
inline constexpr LibraryComponent<detail::DropdownMenuSubTrigger> DropdownMenuSubTrigger{};
inline constexpr LibraryComponent<detail::DropdownMenuSubContent> DropdownMenuSubContent{};

template<typename... C> Node* DropdownMenuLabel(const MenuLabelProps& p, C&&... children) {
  Node* n = div(detail::merge(kDropdownMenuLabel, p.classes), forward<C>(children)...)->data("slot", "dropdown-menu-label");
  return p.inset ? n->data("inset", "true") : n;
}
template<typename... C> Node* DropdownMenuGroup(const MenuPartProps& p, C&&... children) {
  return div(p.classes, forward<C>(children)...)->role("group")->data("slot", "dropdown-menu-group");
}
inline Node* DropdownMenuSeparator(const MenuPartProps& p) {
  return div(detail::merge(kMenuSeparator, p.classes))
      ->role("separator")
      ->aria("orientation", "horizontal")
      ->data("slot", "dropdown-menu-separator");
}
template<typename... C> Node* DropdownMenuShortcut(const MenuPartProps& p, C&&... children) {
  return el(Tag::Span, detail::merge(kMenuShortcut, p.classes), forward<C>(children)...)
      ->data("slot", "dropdown-menu-shortcut");
}

// ---- ContextMenu

namespace detail {

// Where the context menu opened (an empty rect at the pointer, window logical px) and its state.
struct ContextMenuAnchor {
  Rect at;
  StateHandle<Rect> set;
  bool operator==(const ContextMenuAnchor& o) const {
    return at == o.at && set.index == o.set.index && set.gen == o.set.gen;
  }
};
inline const Context<ContextMenuAnchor> kContextMenuAnchor{};

inline Node* ContextMenu(const ContextMenuProps& p) {
  overlay::Controllable<bool> open = overlay::use_controllable_state(overlay::Controlled<bool>{}, false, p.on_open_change);
  StateHandle<Rect> at = use_state(Rect{});
  Str content_id = use_id();
  Ref<detail::MenuLevel> r = detail::use_menu_level(&detail::kContextMenuStyle, open, {}, {}, p.modal);
  detail::menu_mount_root(r);
  if (detail::MenuLevel* l = r.ptr()) l->context_anchor = at;
  return provide(detail::kContextMenuAnchor, detail::ContextMenuAnchor{at.get(), at},
                    provide(detail::kMenuContext, detail::MenuContext{r, content_id, Str(), open.value}, children()));
}

// The trigger: a ContextMenu event (a secondary click, the Menu key or Shift+F10 on it or inside it)
// opens the menu at its position; an open menu moves there.
inline Node* ContextMenuTrigger(const ContextMenuTriggerProps& p) {
  const detail::MenuContext& c = use_context(detail::kMenuContext);
  const detail::ContextMenuAnchor& a = use_context(detail::kContextMenuAnchor);
  Ref<MenuLevel> r = c.level;
  const Node* only = detail::only_element_child();
  Node* n = only ? clone(only) : el(Tag::Span, p.classes, children());
  Ref<Element*> fallback = use_ref<Element*>(nullptr);
  Ref<Element*> given = static_cast<ElementNode*>(n)->ref_handle;
  if (!given.index) n->ref(fallback);
  if (!detail::node_attr(n, "data-slot")) n->data("slot", "context-menu-trigger");
  n->data("state", overlay::data_state(c.open));
  if (MenuLevel* l = r.ptr()) l->trigger = given.index ? given : fallback;
  if (p.disabled) n->data("disabled", Str());
  return n->on(EventType::ContextMenu, [r, at = a.set, disabled = p.disabled](Event& e) {
    MenuLevel* l = r.ptr();
    if (!l || disabled || e.prevented) return;  // prevented: a nested trigger opened its own menu
    e.prevent_default();
    at.set(Rect{e.pos.x, e.pos.y, e.pos.x, e.pos.y});
    l->set(true);  // last: it calls on_open_change
  });
}

inline Node* ContextMenuContent(const ContextMenuContentProps& p) {
  const detail::ContextMenuAnchor& a = use_context(detail::kContextMenuAnchor);
  return detail::menu_content({.classes = detail::merge(kContextMenuContent, p.classes),
                                   .slot = "context-menu-content",
                                   .portal_slot = "context-menu-portal",
                                   .anchored = {.virtual_anchor = true,
                                                .anchor_rect = a.at,
                                                .side = p.side,
                                                .align = overlay::AnchoredAlign::Start,
                                                .side_offset = 2,
                                                .align_offset = p.align_offset,
                                                .avoid_collisions = p.avoid_collisions,
                                                .collision_padding = p.collision_padding,
                                                .name = "context-menu"},
                                   .loop = p.loop,
                                   .on = p.on});
}

inline Node* ContextMenuItem(const MenuItemProps& p) { return detail::MenuItem(p); }
inline Node* ContextMenuCheckboxItem(const MenuCheckboxItemProps& p) { return detail::MenuCheckboxItem(p); }
inline Node* ContextMenuRadioGroup(const MenuRadioGroupProps& p) { return detail::MenuRadioGroup(p); }
inline Node* ContextMenuRadioItem(const MenuRadioItemProps& p) { return detail::MenuRadioItem(p); }
inline Node* ContextMenuSub(const MenuSubProps& p) { return detail::MenuSub(p); }
inline Node* ContextMenuSubTrigger(const MenuSubTriggerProps& p) { return detail::MenuSubTrigger(p); }
inline Node* ContextMenuSubContent(const MenuSubContentProps& p) { return detail::MenuSubContent(p); }

}  // namespace detail

inline constexpr LibraryComponent<detail::ContextMenu> ContextMenu{};
inline constexpr LibraryComponent<detail::ContextMenuTrigger> ContextMenuTrigger{};
inline constexpr LibraryComponent<detail::ContextMenuContent> ContextMenuContent{};
inline constexpr LibraryComponent<detail::ContextMenuItem> ContextMenuItem{};
inline constexpr LibraryComponent<detail::ContextMenuCheckboxItem> ContextMenuCheckboxItem{};
inline constexpr LibraryComponent<detail::ContextMenuRadioGroup> ContextMenuRadioGroup{};
inline constexpr LibraryComponent<detail::ContextMenuRadioItem> ContextMenuRadioItem{};
inline constexpr LibraryComponent<detail::ContextMenuSub> ContextMenuSub{};
inline constexpr LibraryComponent<detail::ContextMenuSubTrigger> ContextMenuSubTrigger{};
inline constexpr LibraryComponent<detail::ContextMenuSubContent> ContextMenuSubContent{};

template<typename... C> Node* ContextMenuLabel(const MenuLabelProps& p, C&&... children) {
  Node* n = div(detail::merge(kContextMenuLabel, p.classes), forward<C>(children)...)->data("slot", "context-menu-label");
  return p.inset ? n->data("inset", "true") : n;
}
template<typename... C> Node* ContextMenuGroup(const MenuPartProps& p, C&&... children) {
  return div(p.classes, forward<C>(children)...)->role("group")->data("slot", "context-menu-group");
}
inline Node* ContextMenuSeparator(const MenuPartProps& p) {
  return div(detail::merge(kMenuSeparator, p.classes))
      ->role("separator")
      ->aria("orientation", "horizontal")
      ->data("slot", "context-menu-separator");
}
template<typename... C> Node* ContextMenuShortcut(const MenuPartProps& p, C&&... children) {
  return el(Tag::Span, detail::merge(kMenuShortcut, p.classes), forward<C>(children)...)
      ->data("slot", "context-menu-shortcut");
}

}  // namespace iw::ui::components
