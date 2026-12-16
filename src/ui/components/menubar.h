#pragma once
// Application menus: one non-modal menu level per trigger and one horizontal roving group.
// Tab, bare Alt or F10 enters the bar. Left/Right moves between triggers; Down opens a menu.
// While open, Left/Right or hovering a trigger switches menus. Submenu arrows take precedence.
//   Menubar({}, MenubarMenu({},
//          MenubarTrigger({}, "File"),
//          MenubarContent({}, MenubarItem({}, "Print"))))
#include "ui/components/menu.h"
#include "ui/components/roving_focus.h"

namespace iw::ui::components {

inline constexpr Str kMenubar = "flex h-8 items-center gap-1 rounded-none border-b border-border bg-background px-1";
inline constexpr Str kMenubarTrigger =
    "flex items-center rounded-none px-2 py-1 text-sm font-medium outline-hidden select-none hover:bg-primary/10 "
    "hover:text-primary-text focus:bg-primary/10 focus:text-primary-text data-[state=open]:bg-primary/10 "
    "data-[state=open]:text-primary-text";
inline constexpr Str kMenubarContent =
    "z-50 min-w-[12rem] origin-(--ui-menubar-content-transform-origin) overflow-hidden rounded-none border "
    "border-border bg-popover p-1 text-popover-foreground shadow-lg data-[side=bottom]:slide-in-from-top-2 "
    "data-[side=left]:slide-in-from-right-2 data-[side=right]:slide-in-from-left-2 data-[side=top]:slide-in-from-bottom-2 "
    "data-[state=closed]:fade-out-0 data-[state=closed]:zoom-out-95 data-[state=open]:animate-in "
    "data-[state=open]:fade-in-0 data-[state=open]:zoom-in-95";
inline constexpr Str kMenubarSubContent =
    "z-50 min-w-[8rem] origin-(--ui-menubar-content-transform-origin) overflow-hidden rounded-none border "
    "border-border bg-popover p-1 text-popover-foreground shadow-lg data-[side=bottom]:slide-in-from-top-2 "
    "data-[side=left]:slide-in-from-right-2 data-[side=right]:slide-in-from-left-2 data-[side=top]:slide-in-from-bottom-2 "
    "data-[state=closed]:animate-out data-[state=closed]:fade-out-0 data-[state=closed]:zoom-out-95 "
    "data-[state=open]:animate-in data-[state=open]:fade-in-0 data-[state=open]:zoom-in-95";
inline constexpr Str kMenubarCheckboxItem =
    "group/menu-item relative flex cursor-default items-center gap-2 rounded-none py-1.5 pe-2 ps-8 text-sm outline-hidden select-none "
    "focus:bg-primary/10 focus:text-primary-text data-[disabled]:pointer-events-none "
    "data-[disabled]:opacity-50 [&_svg]:pointer-events-none [&_svg]:shrink-0 [&_svg:not([class*='size-'])]:size-4";
inline constexpr Str kMenubarSubTrigger =
    "group/menu-item flex cursor-default items-center rounded-none px-2 py-1.5 text-sm outline-none select-none "
    "focus:bg-primary/10 focus:text-primary-text data-[inset]:ps-8 data-[state=open]:bg-accent/80 "
    "data-[state=open]:text-accent-foreground";

struct MenubarProps {
  Str classes;
  Str default_value;  // initially open menu; empty starts closed
  overlay::Controlled<Str> value;  // set: controlled, changes are requested via on_value_change, including empty to close
  bool loop = true;
  Fn<void(Str)> on_value_change;  // valid during the call only: copy it to keep it, e.g. [s](Str v) { s.set(String(v)); }
  void own() { value.own(); }  // component calls it: copies a String value (overlay::Controlled)
};
struct MenubarMenuProps { Str value; };  // empty: generate an id
struct MenubarContentProps {
  Str classes;
  Side side = SideBottom;
  overlay::AnchoredAlign align = overlay::AnchoredAlign::Start;
  f32 side_offset = 8, align_offset = -4;
  bool avoid_collisions = true;
  overlay::Insets collision_padding;
  bool sticky_always = false, hide_when_detached = false, loop = false;
  MenuContentCallbacks on;
};

namespace detail {
inline constexpr MenuStyle kMenubarStyle = {
    "menubar", kMenubarSubContent, kDropdownMenuItem, kMenubarCheckboxItem, kMenubarCheckboxItem,
    kMenubarSubTrigger, "ms-auto h-4 w-4 rtl:rotate-180", "menubar-sub-content", "menubar-item", "menubar-checkbox-item",
    "menubar-radio-item", "menubar-radio-group", "menubar-sub-trigger"};

struct MenubarState {
  overlay::ControllableSetter<Str> set;
  bool alt_down = false;
  RovingCurrent current;
  Ref<MenuLevel> active;
  RovingFocusOptions options{"menubar", "menubar-trigger", "open", Orientation::Horizontal};
  Str value() const { return set.current(); }
};
struct MenubarContext {
  Ref<MenubarState> bar;
  Str value;
  bool operator==(const MenubarContext& o) const {
    return bar.index == o.bar.index && bar.gen == o.bar.gen && value == o.value;
  }
};
inline const Context<MenubarContext> kMenubarContext{};

inline const char* menubar_diagnostic(const MenubarContext& b, const MenuContext* menu) {
  if (!b.bar.ptr()) return "Menubar part outside Menubar: wrap the menus in Menubar(ui, {...}, ...)";
  if (menu && (!menu->level.ptr() || menu->level.get().style != &kMenubarStyle))
    return "Menubar trigger or content outside MenubarMenu: wrap both in MenubarMenu(ui, {...}, ...)";
  return nullptr;
}

inline const MenubarContext& menubar_context([[maybe_unused]] const MenuContext* menu = nullptr) {
  const auto& b = use_context(kMenubarContext);
#if IW_DEBUG
  if (const char* m = menubar_diagnostic(b, menu)) IW_PANIC("%s", m);
#endif
  return b;
}

inline void menubar_change(Ref<MenubarState> bar, Str menu, bool open) {
  MenubarState* b = bar.ptr();
  if (!b || (b->value() == menu) == open) return;  // ignore a stale dismissal while switching
  // The setter hands both upcalls a copy, so the owner may unmount during either.
  b->set(open ? menu : Str{});
}

inline void menubar_key(Ref<MenubarState> bar, Document* doc, Event& e) {
  using platform::Key;
  MenubarState* b = bar.ptr();
  if (!b) return;
  if (e.type == EventType::KeyDown && !e.repeat)
    b->alt_down = e.key == Key::Alt && !(e.mods & ~platform::ModAlt) && !e.prevented;
  bool alt = e.type == EventType::KeyUp && e.key == Key::Alt && b->alt_down && !(e.mods & ~platform::ModAlt);
  if (e.type == EventType::KeyUp) b->alt_down = false;
  bool shortcut = alt || (e.type == EventType::KeyDown && e.key == Key::F10 && !e.mods && !e.repeat);
  bool arrow = e.type == EventType::KeyDown && !e.mods && (e.key == Key::Left || e.key == Key::Right);
  if (e.prevented || (!shortcut && !(arrow && b->value().len() && e.target))) return;
  Element* group = b->current.get().group.get();
  if (!group || is_inert(doc, group)) return;
  if (shortcut) {
    if (Element* to = roving_entry(group, b->options, roving_current(b->current))) {
      e.prevent_default();
      focus(doc, to, true);
    }
    return;
  }
  auto* c = context_at(e.target, kMenuContentContext);
  MenuLevel* level = c ? c->level.ptr() : nullptr;
  MenuLevel* root = level ? level->root.ptr() : nullptr;
  Element* from = root ? root->trigger.get() : nullptr;
  if (!from || !menu_live(level) || !overlay_within(group, from)) return;
  auto* owner = context_at(from, kMenubarContext);
  if (!owner || owner->bar.ptr() != b) return;
  bool back = (e.key == Key::Left) != (b->options.rtl || ui::detail::is_rtl(group));
  Element* to = roving_seek(group, from, b->options, back);
  if (!to && b->options.loop) to = roving_seek(group, group, b->options, back);
  if (to && to != from) {
    auto* target = context_at(to, kMenuContext);
    if (MenuLevel* next = target ? target->level.ptr() : nullptr) {
      e.prevent_default();
      next->set(true);
    }
  }
}

inline Node* Menubar(const MenubarProps& p) {
#if IW_DEBUG
  overlay_detail::check_fixed_value(p.value, bool(p.on_value_change),
                                    "Menubar: .value with no on_value_change drops every change; "
                                    "use .default_value for a starting value");
#endif
  auto bar = use_ref(detail::MenubarState{});
  auto open = overlay::use_controllable_state(p.value, p.default_value, p.on_value_change);
  auto current = use_ref(detail::RovingState{});
  auto& b = bar.get();
  b.set = open.set;
  b.options.loop = p.loop;
  b.current = current;
  use_effect([bar, doc = document()] {
    auto key = [bar, doc](Event& e) { detail::menubar_key(bar, doc, e); };
    u32 down = add_document_listener(doc, EventType::KeyDown, key);
    u32 up = add_document_listener(doc, EventType::KeyUp, key);
    u32 press = add_document_listener(doc, EventType::PointerDown, [bar](Event&) {
      if (auto* b = bar.ptr()) b->alt_down = false;
    }, true);
    return [doc, down, up, press] {
      remove_document_listener(doc, down);
      remove_document_listener(doc, up);
      remove_document_listener(doc, press);
    };
  });
  Node* group = div(detail::merge(kMenubar, p.classes), children())
                    ->role("menubar")->aria("orientation", "horizontal")->data("slot", "menubar");
  return provide(detail::kMenubarContext, detail::MenubarContext{bar, open.value},
                    roving_group(group, b.options, current, false));
}

inline Node* MenubarMenu(const MenubarMenuProps& p) {
  const auto& b = detail::menubar_context();
  Str trigger_id = use_id(), content_id = use_id();
  Str value = p.value.len() ? str(p.value) : trigger_id;
  auto trigger = use_ref<Element*>(nullptr);
  auto open = overlay::use_controllable_state(overlay::Controlled<bool>(b.value == value), false,
      Fn<void(bool)>([bar = b.bar, value](bool v) { detail::menubar_change(bar, value, v); }));
  auto level = detail::use_menu_level(&detail::kMenubarStyle, open, trigger, {}, false);
  detail::menu_mount_root(level);
  if (open.value && b.bar.ptr()) b.bar.get().active = level;
  return provide(detail::kMenuContext, detail::MenuContext{level, content_id, trigger_id, open.value}, children());
}

inline Node* MenubarTrigger(const MenuTriggerProps& p) {
  using platform::Key;
  const auto& c = use_context(detail::kMenuContext);
  const auto& b = detail::menubar_context(&c);
  auto r = c.level;
  Node* n = detail::trigger_node(detail::merge(kMenubarTrigger, p.classes), "menubar-trigger")
      ->data("slot", "menubar-trigger")->role("menuitem")->attr("id", c.trigger_id)
      ->aria("haspopup", "menu")->aria("expanded", c.open ? Str("true") : Str("false"))->data("state", overlay::data_state(c.open));
  if (c.open) n->aria("controls", c.content_id);
  if (p.disabled) n->disabled()->data("disabled", Str())->aria("disabled", "true");
  if (!b.bar.ptr() || !r.ptr()) return n;
  roving_item(n, Orientation::Horizontal, b.bar.get().current, r.get().trigger, p.disabled);
  if (p.disabled) return n;
  return n->on(EventType::PointerDown, [r](Event& e) {
    auto* l = r.ptr();
    if (!l || e.prevented || !detail::menu_toggle_press(e)) return;
    e.prevent_default();
    const u32 press = e.press;
    release_pointer_capture(l->doc, e.pointer.id);  // this contact's only
    if ((l = r.ptr())) {
      bool next = !l->open;
      l->interacted_outside = false;  // this trigger press belongs to its menu
      l->drag_press = next ? press : 0;
      auto set = l->set;
      set(next);
    }
  })->on(EventType::PointerMove, [r, bar = b.bar](Event&) {
    auto* active = bar.ptr() ? bar.get().active.ptr() : nullptr;
    if (auto* l = r.ptr(); l && !l->open && active && active->open && active->content.get()) l->set(true);
  })->on(EventType::KeyDown, [r](Event& e) {
    auto* l = r.ptr();
    if (!l || e.prevented || e.mods || (e.key != Key::Enter && e.key != Key::Down && e.key != Key::Space)) return;
    e.prevent_default();
    l->set(e.key == Key::Down || !l->open);
  });
}

inline Node* MenubarContent(const MenubarContentProps& p) {
  const auto& c = use_context(detail::kMenuContext);
  auto bar = detail::menubar_context(&c).bar;
  auto trigger = c.level.get().trigger;
  auto cb = use_ref(MenuContentCallbacks{});
  cb.set(p.on);
  MenuContentCallbacks on = p.on;
  on.on_close_auto_focus = [bar, cb](Event& e) {
    if (auto* h = cb.ptr()) detail::call_handler(h->on_close_auto_focus, e);
    if (bar.ptr() && bar.get().value().len()) e.prevent_default();
  };
  on.on_interact_outside = [bar, cb](Event& e) {
    // Inspect the target before user code, which may remove it or replace the bar.
    bool trigger_press = false;
    if (bar.ptr() && e.type == EventType::PointerDown && detail::menu_toggle_press(e)) {
      auto* owner = context_at(e.target, detail::kMenubarContext);
      if (owner && owner->bar.ptr() == bar.ptr())
        for (Element* t = e.target; t && t != bar.get().current.get().group.get(); t = t->parent)
          if (detail::roving_slot(t, "menubar-trigger") && is_focusable(t)) {
            trigger_press = true;
            break;
          }
    }
    if (auto* h = cb.ptr()) detail::call_handler(h->on_interact_outside, e);
    if (trigger_press) e.prevent_default();
  };
  return detail::menu_content({.classes = detail::merge(kMenubarContent, p.classes), .slot = "menubar-content",
      .portal_slot = "menubar-portal", .anchored = {.anchor = trigger, .side = p.side, .align = p.align,
      .side_offset = p.side_offset, .align_offset = p.align_offset, .avoid_collisions = p.avoid_collisions,
      .collision_padding = p.collision_padding, .sticky_always = p.sticky_always,
      .hide_when_detached = p.hide_when_detached, .name = "menubar"}, .return_focus = trigger, .loop = p.loop, .on = on});
}

inline Node* MenubarItem(const MenuItemProps& p) { return detail::MenuItem(p); }
inline Node* MenubarCheckboxItem(const MenuCheckboxItemProps& p) { return detail::MenuCheckboxItem(p); }
inline Node* MenubarRadioGroup(const MenuRadioGroupProps& p) { return detail::MenuRadioGroup(p); }
inline Node* MenubarRadioItem(const MenuRadioItemProps& p) { return detail::MenuRadioItem(p); }
inline Node* MenubarSub(const MenuSubProps& p) { return detail::MenuSub(p); }
inline Node* MenubarSubTrigger(const MenuSubTriggerProps& p) { return detail::MenuSubTrigger(p); }
inline Node* MenubarSubContent(const MenuSubContentProps& p) { return detail::MenuSubContent(p); }

}  // namespace detail

inline constexpr LibraryComponent<detail::Menubar> Menubar{};
inline constexpr LibraryComponent<detail::MenubarMenu> MenubarMenu{};
inline constexpr LibraryComponent<detail::MenubarTrigger> MenubarTrigger{};
inline constexpr LibraryComponent<detail::MenubarContent> MenubarContent{};
inline constexpr LibraryComponent<detail::MenubarItem> MenubarItem{};
inline constexpr LibraryComponent<detail::MenubarCheckboxItem> MenubarCheckboxItem{};
inline constexpr LibraryComponent<detail::MenubarRadioGroup> MenubarRadioGroup{};
inline constexpr LibraryComponent<detail::MenubarRadioItem> MenubarRadioItem{};
inline constexpr LibraryComponent<detail::MenubarSub> MenubarSub{};
inline constexpr LibraryComponent<detail::MenubarSubTrigger> MenubarSubTrigger{};
inline constexpr LibraryComponent<detail::MenubarSubContent> MenubarSubContent{};

template<typename... C> Node* MenubarLabel(const MenuLabelProps& p, C&&... children) {
  Node* n = div(detail::merge(kDropdownMenuLabel, p.classes), forward<C>(children)...)->data("slot", "menubar-label");
  return p.inset ? n->data("inset", "true") : n;
}
template<typename... C> Node* MenubarGroup(const MenuPartProps& p, C&&... children) {
  return div(p.classes, forward<C>(children)...)->role("group")->data("slot", "menubar-group");
}
inline Node* MenubarSeparator(const MenuPartProps& p) {
  return div(detail::merge(kMenuSeparator, p.classes))->role("separator")
      ->aria("orientation", "horizontal")->data("slot", "menubar-separator");
}
template<typename... C> Node* MenubarShortcut(const MenuPartProps& p, C&&... children) {
  return el(Tag::Span, detail::merge(kMenuShortcut, p.classes), forward<C>(children)...)->data("slot", "menubar-shortcut");
}

}  // namespace iw::ui::components
