#pragma once
#include "ui/components/numeric_attr.h"
// Toggle Group: toggles sharing a value. Single
// (the default): at most one pressed, a press on the pressed one releases it, items are role radio
// with aria-checked; multiple: each item toggles its value in the list (aria-pressed). The group is
// role group and a roving focus group (ui/components/roving_focus.h: one Tab stop, arrows between
// the items, disabled ones skipped) unless roving_focus is off (every item a Tab stop). The items
// take the group's variant and size; spacing 0 joins them (shared borders, outer corners rounded),
// other spacings set the gap (in spacing units, the --gap variable the component's classes read).
//
//   ToggleGroup({.multiple = true, .variant = ToggleVariant::Outline},
//               ToggleGroupItem({.value = "bold", .label = "Toggle bold"}, icon("h-4 w-4", icons::Bold)),
//               ToggleGroupItem({.value = "italic", .label = "Toggle italic"}, icon("h-4 w-4", icons::Italic)));
#include "base/hash.h"
#include "ui/components/roving_focus.h"
#include "ui/components/toggle.h"

namespace iw::ui::components {

constexpr Str kToggleGroup =
    "group/toggle-group flex w-fit items-center gap-[--spacing(var(--gap))] rounded-none "
    "bg-background";
inline constexpr Str kToggleGroupItem =
    "w-auto shrink-0 data-[state=on]:z-[1] focus:z-10 focus-visible:z-10 "
    "data-[state=on]:focus:z-10 data-[state=on]:focus-visible:z-10";
inline constexpr Str kToggleGroupItemSpacing =
    "data-[spacing=0]:rounded-none data-[spacing=0]:shadow-none "
    "data-[spacing=0]:data-[variant=outline]:-ms-px "
    "data-[spacing=0]:data-[variant=outline]:first:ms-0 "
    "data-[spacing=0]:data-[variant=outline]:data-[state=on]:[[data-state=on]+&]:border-s-primary-foreground/35";

struct ToggleGroupProps {
  bool multiple = false;  // the reference type="multiple" (default: single)
  // Uncontrolled: the pressed value at mount (multiple: the values, separated by spaces).
  Str default_value;
  // Controlled when set: the pressed value(s); presses call on_value_change only.
  overlay::Controlled<Str> value;
  bool disabled = false;
  bool roving_focus = true;  // off: every item is a Tab stop and arrows do nothing
  Orientation orientation = Orientation::Unset;
  bool loop = true;
  bool rtl = false;  // dir="rtl"
  ToggleVariant variant = ToggleVariant::Default;
  ToggleSize size = ToggleSize::Default;
  u8 spacing = 0;  // the gap between the items in spacing units; 0 joins them
  Str classes;
  Str label;
  // The new value (multiple: space separated), valid during the call only: copy it to keep it, String(v).
  Fn<void(Str value)> on_value_change;
  void own() { value.own(); }  // component calls it: copies a String value (overlay::Controlled)
};

struct ToggleGroupItemProps {
  Str value;  // unique within its group, without spaces
  bool disabled = false;
  Str label;  // aria-label
  Str classes;
  bool operator==(const ToggleGroupItemProps& o) const {
    return detail::same_view(value, o.value) && disabled == o.disabled && detail::same_view(label, o.label) &&
           detail::same_view(classes, o.classes);
  }
};

namespace detail {

// Slots own their keys; the index and linked selection keep lookups and a local toggle O(1).
// Keep selection order for the public callback, even when selected items are not mounted.
struct ToggleMembers {
  static constexpr u32 none = ~0u;
  struct Entry {
    String name;
    StateHandle<bool> subscriber;
    u32 prev = none, next = none;
    bool selected = false;
  };
  HashMap<Str, u32> index;
  Array<Entry> entries;
  u32 first = none, last = none, spare = none;
  bool initialized = false, was_controlled = false, was_multiple = false;
  String controlled_snapshot, published;

  u32 slot(Str value) {
    if (auto* present = index.find(value)) return *present;
    u32 i = spare;
    if (i == none) { i = entries.len; entries.push(Entry{}); }
    else { spare = entries[i].next; entries[i].next = none; }
    Entry& e = entries[i];
    e.name.clear();
    e.name.append(value);
    index.set(e.name.str(), i);
    return i;
  }
  bool has(Str v) const {
    auto* i = index.find(v);
    return i && entries[*i].selected;
  }
  void release_unused(u32 i) {
    Entry& e = entries[i];
    if (e.selected || e.subscriber.gen) return;
    index.remove(e.name.str());
    e.next = spare;
    spare = i;
  }
  void change(u32 i, bool on) {
    Entry& e = entries[i];
    if (e.selected == on) return;
    e.selected = on;
    if (on) {
      if (last != none) entries[last].next = i;
      else first = i;
      e.prev = last;
      e.next = none;
      last = i;
    } else {
      if (e.prev != none) entries[e.prev].next = e.next;
      else first = e.next;
      if (e.next != none) entries[e.next].prev = e.prev;
      else last = e.prev;
      e.prev = e.next = none;
    }
    if (e.subscriber.alive()) e.subscriber.set(on);
    release_unused(i);
  }
  void replace(Str values, bool multiple) {
    // Reconcile externally supplied values, notifying only members whose boolean changes.
    Array<u32> order;
    HashMap<u32, bool> keep;
    for (usize i = 0; i < values.len();) {
      usize j = i;
      if (multiple) while (j < values.len() && values[j] != ' ') ++j;
      else j = values.len();
      if (j > i) {
        u32 k = slot(sub(values, i, j - i));
        if (!keep.contains(k)) { keep.set(k, true); order.push(k); }
      }
      i = j + 1;
    }
    for (u32 k = first; k != none;) {
      u32 next = entries[k].next;
      if (!keep.contains(k)) change(k, false);
      k = next;
    }
    for (u32 k : order) change(k, true);
    first = last = none;
    for (u32 k : order) {
      if (last != none) entries[last].next = k;
      else first = k;
      entries[k].prev = last;
      entries[k].next = none;
      last = k;
    }
  }
  // For controlled presses, describe a hypothetical edit without changing the store.
  Str serialize(Str omit = {}, Str append = {}) {
    published.clear();
    auto add = [&](Str v) {
      if (published.len()) published.append(' ');
      published.append(v);
    };
    for (u32 k = first; k != none; k = entries[k].next)
      if (entries[k].name.str() != omit) add(entries[k].name.str());
    if (append.len()) add(append);
    return published.str();
  }
};

struct ToggleGroupContext {
  Ref<ToggleMembers> members;
  Ref<Fn<void(Str)>> on_value_change;  // the latest callback
  RovingCurrent current;
  Orientation orientation = Orientation::Unset;
  ToggleVariant variant = ToggleVariant::Default;
  ToggleSize size = ToggleSize::Default;
  u8 spacing = 0;
  bool multiple = false, controlled = false, disabled = false, roving = true;
  bool operator==(const ToggleGroupContext& o) const {
    return members.index == o.members.index && members.gen == o.members.gen && orientation == o.orientation &&
           variant == o.variant && size == o.size && spacing == o.spacing && multiple == o.multiple &&
           controlled == o.controlled && disabled == o.disabled && roving == o.roving;
  }
};
inline const Context<ToggleGroupContext> kToggleGroupContext{};

struct TogglePress {
  ToggleGroupContext group;
  Str value;
};

// A press on an item: single, it becomes the value or (pressed) clears it; multiple, it joins or
// leaves the list. Uncontrolled, the state changes in place (its buffer reused).
inline void toggle_group_press(const TogglePress& p) {
  const ToggleGroupContext& g = p.group;
  ToggleMembers& m = g.members.get();
  bool on = !m.has(p.value);
  auto* callback = g.on_value_change.ptr();
  if (g.controlled) {
    if (callback && *callback) (*callback)(!g.multiple ? (on ? p.value : Str{}) :
                                          on ? m.serialize({}, p.value) : m.serialize(p.value));
    return;
  }
  if (!g.multiple && m.first != ToggleMembers::none && on) m.change(m.first, false);
  m.change(m.slot(p.value), on);
  if (callback && *callback) (*callback)(g.multiple ? m.serialize() : on ? p.value : Str{});
}

inline constexpr Str kToggleGroupItemBase =
    "inline-flex items-center justify-center gap-1.5 rounded-none text-sm font-semibold whitespace-nowrap "
    "outline-none cursor-pointer hover:bg-accent hover:text-foreground focus-visible:ring-1 "
    "focus-visible:ring-ring disabled:pointer-events-none disabled:opacity-50 "
    "aria-invalid:border-destructive aria-invalid:ring-1 aria-invalid:ring-destructive "
    "data-[state=on]:bg-primary data-[state=on]:text-primary-foreground data-[state=on]:border-primary "
    "data-[state=on]:hover:bg-primary/90 data-[state=on]:hover:text-primary-foreground "
    "[&_svg]:pointer-events-none [&_svg]:shrink-0 [&_svg:not([class*='size-'])]:size-4";
inline constexpr Str kToggleGroupItemVariants[] = {
    "bg-transparent text-foreground",
    "border border-input bg-background text-foreground",
};
inline constexpr Str kToggleGroupItemSizes[] = {
    "h-8 min-w-8 px-3 gap-2",
    "h-7 min-w-7 px-2.5 gap-1.5 text-xs",
    "h-9 min-w-9 px-3.5 gap-2",
};
static_assert(IW_COUNT(kToggleGroupItemVariants) == (u32)ToggleVariant::Count &&
              IW_COUNT(kToggleGroupItemSizes) == (u32)ToggleSize::Count);
inline constexpr auto kToggleGroupItemClasses = class_literals::variants<
    kToggleGroupItemBase, kToggleGroupItemVariants, kToggleGroupItemSizes, kToggleGroupItem, kToggleGroupItemSpacing>();
inline constexpr Str toggle_group_item_classes(ToggleVariant v, ToggleSize s) {
  return kToggleGroupItemClasses[(u32)v][(u32)s];
}

// <ToggleGroup>: its children are ToggleGroupItem components.
inline Node* ToggleGroup(const ToggleGroupProps& p) {
#if IW_DEBUG
  overlay_detail::check_fixed_value(p.value, p.on_value_change || p.disabled,
                                    "ToggleGroup: .value with no on_value_change drops every change; "
                                    "use .default_value for a starting value");
#endif
  auto members = use_ref(detail::ToggleMembers{});
  auto& store = members.get();
  if (p.value.set &&
      (!store.was_controlled || store.was_multiple != p.multiple || store.controlled_snapshot.str() != p.value.value)) {
    store.controlled_snapshot.clear();
    store.controlled_snapshot.append(p.value.value);
    store.replace(store.controlled_snapshot.str(), p.multiple);
  } else if (!store.initialized) {
    store.replace(p.default_value, p.multiple);
  }
  store.initialized = true;
  store.was_controlled = p.value.set;
  store.was_multiple = p.multiple;
  Ref<Fn<void(Str)>> on_change = use_ref<Fn<void(Str)>>(nullptr);
  on_change.set(p.on_value_change);
  detail::RovingCurrent current = use_ref(detail::RovingState{});
  detail::ToggleGroupContext c;
  c.members = members;
  c.on_value_change = on_change;
  c.current = current;
  c.orientation = p.orientation;
  c.variant = p.variant;
  c.size = p.size;
  c.spacing = p.spacing;
  c.multiple = p.multiple;
  c.controlled = p.value.set;
  c.disabled = p.disabled;
  c.roving = p.roving_focus;
  static constexpr Str kVariantNames[] = {"default", "outline"};
  static constexpr Str kSizeNames[] = {"default", "sm", "lg"};
  Str spacing = detail::byte_decimal(p.spacing);
  Node* n = div(detail::merge(kToggleGroup, p.classes), children())
                ->role("group")
                ->data("slot", "toggle-group")
                ->data("variant", kVariantNames[(u32)p.variant])
                ->data("size", kSizeNames[(u32)p.size])
                ->attr("data-spacing", spacing)
                ->var("--gap", spacing);
  if (p.rtl) n->attr("dir", "rtl");
  if (p.label.len()) n->aria("label", p.label);
  if (p.roving_focus) {
    roving_group(n,
                 {.group_slot = "toggle-group",
                  .item_slot = "toggle-group-item",
                  .active_state = "on",
                  .orientation = p.orientation,
                  .loop = p.loop,
                  .rtl = p.rtl},
                 current, p.disabled);
  } else if (auto* s = current.ptr()) {
    s->group = {};
    s->last = {};
  }
  return provide(detail::kToggleGroupContext, c, n);
}

// <ToggleGroupItem value=...>: a toggle of the group; the children are its icon and label.
inline Node* ToggleGroupItem(const ToggleGroupItemProps& p) {
  const detail::ToggleGroupContext& g = use_context(detail::kToggleGroupContext);
  Ref<Element*> self = use_ref<Element*>(nullptr);
  auto members = g.members;
  bool pressed = p.value.len() && members.get().has(p.value);
  auto signal = use_state(pressed);
  Str value = str(p.value);
  use_layout_effect([members, signal, value]() -> Fn<void()> {
    u32 i = members.get().slot(value);
    members.get().entries[i].subscriber = signal;
    signal.set(members.get().entries[i].selected);
    return [members, signal, i] {
      if (!members.ptr()) return;
      auto& e = members.get().entries[i];
      if (e.subscriber.index != signal.index || e.subscriber.gen != signal.gen) return;
      e.subscriber = {};
      members.get().release_unused(i);
    };
  }, members.index, members.gen, value);
  bool disabled = g.disabled || p.disabled;
  static constexpr Str kVariantNames[] = {"default", "outline"};
  static constexpr Str kSizeNames[] = {"default", "sm", "lg"};
  detail::TogglePress* press = alloc<detail::TogglePress>(1);  // callbacks capture 32 bytes
  IW_NEW(press) detail::TogglePress{g, value};
  Node* n = el(Tag::Button, detail::merge(detail::toggle_group_item_classes(g.variant, g.size), p.classes), children())
                ->attr("type", "button")
                ->data("state", pressed ? Str("on") : Str("off"))
                ->data("slot", "toggle-group-item")
                ->data("variant", kVariantNames[(u32)g.variant])
                ->data("size", kSizeNames[(u32)g.size])
                ->attr("data-spacing", detail::byte_decimal(g.spacing))
                ->on_click([press] { detail::toggle_group_press(*press); });
  // Single: the items are radios (the reference), multiple: toggles.
  if (g.multiple) n->aria("pressed", pressed ? Str("true") : Str("false"));
  else n->role("radio")->aria("checked", pressed ? Str("true") : Str("false"));
  if (disabled) n->data("disabled", "")->disabled();
  if (p.label.len()) n->aria("label", p.label);
  if (g.roving) return roving_item(n, g.orientation, g.current, self, disabled);
  return n;
}

}  // namespace detail

inline constexpr LibraryComponent<detail::ToggleGroup> ToggleGroup{};
inline constexpr LibraryComponent<detail::ToggleGroupItem> ToggleGroupItem{};

}  // namespace iw::ui::components
