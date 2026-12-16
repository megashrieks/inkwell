#pragma once
// Roving focus (the default RovingFocusGroup) for groups that Tab treats as one stop: radio groups, toggle
// groups and tab lists.
//   - The group is the entry stop (tabindex 0; -1 when disabled). Only the focused item has
//     tabindex 0; the others have -1. Tab from an item leaves the group, and Shift+Tab from
//     one goes to what precedes the group (the default tabbing back out).
//   - When the keyboard focuses the group from outside (Tab, Shift+Tab), the focus moves on to its
//     first active item (checked, pressed, selected), else the item focused last, else the first item
//     that can take focus. A pointer press on the group itself leaves the focus there.
//   - Arrow keys move between the items that can take focus (disabled ones are skipped): left and
//     right in a horizontal group, up and down in a vertical one, both pairs without an orientation;
//     right to left (rtl) swaps left and right. Home and PageUp go to the first, End and PageDown to
//     the last; loop wraps around at the ends. Arrows with modifiers are left alone.
// The family marks its group and its items with data-slot values (an item belongs to its nearest
// group of the family) and its active items with a data-state value. Moving the focus renders
// nothing: the keys and the entry walk the group's elements.
#include "ui/components/common.h"
#include "ui/events.h"

namespace iw::ui::components {

struct RovingFocusOptions {
  Str group_slot;    // data-slot of the group element ("radio-group")
  Str item_slot;     // data-slot of its items ("radio-group-item")
  Str active_state;  // data-state of an active item ("checked")
  Orientation orientation = Orientation::Unset;
  bool loop = true;
  bool rtl = false;
  bool click_on_arrow = false;  // a radio group checks the radio the arrows move to
};

namespace detail {

// Which item had the focus last: the item's own element ref (generation checked: null once gone).
struct RovingState {
  Ref<Element*> group, last;
  u32 enabled = 0;
};
using RovingCurrent = Ref<RovingState>;

inline void update_entry_stop(RovingCurrent current, Document* doc) {
  RovingState* s = current.ptr();
  if (!s) return;
  Element* group = s->group.get();
  bool item_focused = doc->focus && doc->focus == s->last.get() && is_focusable(doc->focus);
  if (group) group->tab_index = s->enabled && !item_focused ? 0 : -2;
}

inline bool roving_slot(const Element* el, Str slot) {
  const Attr* a = find_attr(el, "data-slot");
  return a && a->value == slot;
}

// Walk the group without allocating or imposing a limit on its item count.
template<typename Visit> inline void roving_items(Element* group, const RovingFocusOptions& o, Visit visit) {
  for (Element* el = group->first; el;) {
    bool nested = roving_slot(el, o.group_slot);
    if (!nested && roving_slot(el, o.item_slot) && is_focusable(el) && !visit(el)) return;
    if (el->first && !nested) {
      el = el->first;
      continue;
    }
    while (el && el != group && !el->next) el = el->parent;
    if (!el || el == group) break;
    el = el->next;
  }
}

inline bool roving_active(const Element* el, Str state) {
  const Attr* a = find_attr(el, "data-state");
  return a && a->value == state;
}

// Where the keyboard focus goes when it enters the group: its first active item, else the item
// focused last, else its first item that can take focus.
inline Element* roving_entry(Element* group, const RovingFocusOptions& o, Element* current) {
  Element* entry = nullptr;
  roving_items(group, o, [&](Element* el) {
    bool active = roving_active(el, o.active_state);
    if (!entry || active || el == current) entry = el;
    return !active;
  });
  return entry;
}

struct RovingHandlers {
  Ui* ui;
  const RovingFocusOptions* o;  // in the render region of the group's latest render
  RovingCurrent current;
};

inline Element* roving_current(RovingCurrent current) {
  return current.ptr() ? current.get().last.get() : nullptr;
}

// Focus on the group element: from outside and from the keyboard, on to its entry item.
inline void roving_group_focus(const RovingHandlers& h, Event& e) {
  Element* group = e.current;
  if (e.target != group || !last_input_keyboard(h.ui->document())) return;
  for (const Element* p = e.related; p; p = p->parent)
    if (p == group) return;  // from one of its items: tabbing back out
  if (Element* to = roving_entry(group, *h.o, roving_current(h.current)))
    focus_into_view(h.ui->document(), to, group);  // its handlers may unmount the group
}

// Start at an edge or continue next to the current item. Skip nested groups and item
// contents as units; a usual adjacent-item move inspects just the next sibling.
inline Element* roving_seek(Element* group, Element* from, const RovingFocusOptions& o, bool back) {
  Element* el = from;
  if (back) {
    if (el == group) el = group->last;
    else {
      while (el != group && !el->prev) el = el->parent;
      el = el == group ? nullptr : el->prev;
    }
    while (el) {
      while (el->last && !roving_slot(el, o.group_slot) && !roving_slot(el, o.item_slot)) el = el->last;
      if (roving_slot(el, o.item_slot) && is_focusable(el)) return el;
      while (el != group && !el->prev) el = el->parent;
      el = el == group ? nullptr : el->prev;
    }
  } else {
    for (;;) {
      if (el->first && (el == group || (!roving_slot(el, o.group_slot) && !roving_slot(el, o.item_slot)))) el = el->first;
      else {
        while (el != group && !el->next) el = el->parent;
        if (el == group) break;
        el = el->next;
      }
      if (roving_slot(el, o.item_slot) && is_focusable(el)) return el;
    }
  }
  return nullptr;
}

// Keys on an item of the group (bubbling to the group element).
inline void roving_group_key(const RovingHandlers& h, Event& e) {
  using platform::Key;
  Element* group = e.current;
  Element* item = e.target;
  if (!item || item == group || !roving_slot(item, h.o->item_slot)) return;
  for (Element* p = item->parent; p && p != group; p = p->parent)
    if (roving_slot(p, h.o->group_slot)) return;  // an item of a nested group
  u8 mods = e.mods & (platform::ModCtrl | platform::ModAlt | platform::ModSuper | platform::ModShift);
  Document* doc = h.ui->document();
  Key k = e.key;
  if ((h.o->rtl || ui::detail::is_rtl(group)) && (k == Key::Left || k == Key::Right)) k = k == Key::Left ? Key::Right : Key::Left;
  Orientation orient = h.o->orientation;
  if (orient == Orientation::Vertical && (k == Key::Left || k == Key::Right)) return;
  if (orient == Orientation::Horizontal && (k == Key::Up || k == Key::Down)) return;
  enum { None, Prev, Next, First, Last } intent = None;
  if (k == Key::Left || k == Key::Up) intent = Prev;
  else if (k == Key::Right || k == Key::Down) intent = Next;
  else if (k == Key::Home || k == Key::PageUp) intent = First;
  else if (k == Key::End || k == Key::PageDown) intent = Last;
  if (intent == None || mods) return;
  e.prevent_default();
  bool back = intent == Prev || intent == Last;
  Element* start = intent == First || intent == Last ? group : item;
  Element* to = roving_seek(group, start, *h.o, back);
  if (!to && h.o->loop && start != group) to = roving_seek(group, group, *h.o, back);
  if (!to || to == item) return;
  // The focus and scroll handlers may unmount the group, releasing h.o's render region with it:
  // read it first, and click only an item that survived with the focus.
  bool select = h.o->click_on_arrow && (intent == Prev || intent == Next);
  if (focus_into_view(doc, to, group) && select) click(doc, to);
}

}  // namespace detail

// The group element of a roving focus group (its component's render): the tab stop and the keys.
// Items register enabled membership with the group and own the tab stop while focused.
inline Node* roving_group(Node* group, const RovingFocusOptions& o, detail::RovingCurrent current, bool disabled) {
  RovingFocusOptions* copy = alloc<RovingFocusOptions>(1);  // callbacks capture 32 bytes: point at a copy
  IW_NEW(copy) RovingFocusOptions(o);
  detail::RovingHandlers h{&current_ui(), copy, current};
  auto root = use_ref<Element*>(nullptr);
  detail::RovingState* s = current.ptr();
  if (s) s->group = root;
  group->ref(root)
      ->tab_index(
          !disabled && s && s->enabled && (!document()->focus || document()->focus != detail::roving_current(current)) ? 0
                                                                                                                             : -1)
      ->on(EventType::Focus, [h](Event& e) { detail::roving_group_focus(h, e); })
      ->on(EventType::KeyDown, [h](Event& e) { detail::roving_group_key(h, e); });
  if (o.orientation != Orientation::Unset) group->data("orientation", orientation_name(o.orientation));
  return group;
}

// Focus moves the item into the tab order without requesting a render. Reconciliation of a focused
// item must preserve its tabindex; blur returns it to the group's entry mechanism.
inline Node* roving_item(Node* item, Orientation orientation, detail::RovingCurrent current, Ref<Element*> self,
                         bool disabled) {
  Document* doc = document();
  use_layout_effect(
      [current, doc, disabled]() -> Fn<void()> {
        if (disabled) return {};
        detail::RovingState* s = current.ptr();
        if (!s) return {};
        ++s->enabled;
        detail::update_entry_stop(current, doc);
        return [current, doc] {
          if (detail::RovingState* s = current.ptr()) {
            --s->enabled;
            detail::update_entry_stop(current, doc);
          }
        };
      },
      disabled, current.index, current.gen);
  item->ref(self)
      ->tab_index(self.get() && doc->focus == self.get() ? 0 : -1)
      ->on_focus([current, self](Event& e) {
        detail::RovingState* s = current.ptr();
        if (!s) return;
        s->last = self;
        if (Element* group = s->group.get()) group->tab_index = -2;
        e.current->tab_index = 0;
      })
      ->on_blur([current](Event& e) {
        detail::RovingState* s = current.ptr();
        if (!s) return;
        e.current->tab_index = -2;
        if (Element* group = s->group.get()) group->tab_index = s->enabled ? 0 : -2;
      });
  if (orientation != Orientation::Unset) item->data("orientation", orientation_name(orientation));
  return item;
}

}  // namespace iw::ui::components
