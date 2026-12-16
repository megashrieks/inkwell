#pragma once
// Tabs: a tab list with triggers and content panels. The
// list is a roving focus group: one Tab stop, arrows move focus by orientation, Home and End go to
// the ends. Automatic activation (default) changes the value while arrows move. Manual activation
// keeps the current value until Enter or Space on the focused trigger.
#include "ui/components/roving_focus.h"
#include "ui/overlay.h"

namespace iw::ui::components {

enum class TabsListVariant : u8 { Default, Line, Count };

constexpr Str kTabs = "group/tabs flex gap-2 data-[orientation=horizontal]:flex-col";
inline constexpr Str kTabsListBase =
    "group/tabs-list inline-flex w-fit items-center rounded-none bg-transparent p-0 text-muted-foreground "
    "group-data-[orientation=vertical]/tabs:h-fit group-data-[orientation=vertical]/tabs:flex-col";
inline constexpr Str kTabsListVariants[] = {
    "gap-2",
    "gap-4 border-b border-border group-data-[orientation=vertical]/tabs:border-b-0 group-data-[orientation=vertical]/tabs:border-e",
};
constexpr Str kTabsTrigger =
    "relative inline-flex items-center justify-center gap-1.5 rounded-none text-sm whitespace-nowrap outline-none "
    "cursor-pointer transition-colors group-data-[orientation=vertical]/tabs:w-full "
    "group-data-[orientation=vertical]/tabs:justify-start focus-visible:ring-1 focus-visible:ring-ring "
    "disabled:pointer-events-none disabled:opacity-50 [&_svg]:pointer-events-none [&_svg]:shrink-0 "
    "[&_svg:not([class*='size-'])]:size-4 "
    "group-data-[variant=default]/tabs-list:h-7 group-data-[variant=default]/tabs-list:px-3 "
    "group-data-[variant=default]/tabs-list:border group-data-[variant=default]/tabs-list:border-input "
    "group-data-[variant=default]/tabs-list:bg-background group-data-[variant=default]/tabs-list:font-normal "
    "group-data-[variant=default]/tabs-list:text-foreground "
    "group-data-[variant=default]/tabs-list:hover:bg-primary/10 group-data-[variant=default]/tabs-list:hover:text-primary-text "
    "group-data-[variant=default]/tabs-list:hover:border-primary-text "
    "group-data-[variant=default]/tabs-list:data-[state=active]:bg-primary/15 "
    "group-data-[variant=default]/tabs-list:data-[state=active]:text-primary-text "
    "group-data-[variant=default]/tabs-list:data-[state=active]:border-primary-text "
    "group-data-[variant=line]/tabs-list:border-b-2 group-data-[variant=line]/tabs-list:border-transparent "
    "group-data-[variant=line]/tabs-list:bg-transparent group-data-[variant=line]/tabs-list:px-1 "
    "group-data-[variant=line]/tabs-list:py-1.5 group-data-[variant=line]/tabs-list:font-normal "
    "group-data-[orientation=horizontal]/tabs:group-data-[variant=line]/tabs-list:first:ms-3 "
    "group-data-[variant=line]/tabs-list:text-muted-foreground group-data-[variant=line]/tabs-list:hover:text-foreground "
    "group-data-[variant=line]/tabs-list:data-[state=active]:border-foreground "
    "group-data-[variant=line]/tabs-list:data-[state=active]:text-foreground "
    "group-data-[orientation=vertical]/tabs:group-data-[variant=line]/tabs-list:border-b-0 "
    "group-data-[orientation=vertical]/tabs:group-data-[variant=line]/tabs-list:border-e-2";
constexpr Str kTabsContent = "flex-1 pt-4 outline-none";
static_assert(IW_COUNT(kTabsListVariants) == (u32)TabsListVariant::Count);

struct TabsProps {
  Str default_value;                // uncontrolled: the selected value at mount
  overlay::Controlled<Str> value;  // controlled when set: the selected value
  Orientation orientation = Orientation::Horizontal;
  bool manual = false;  // true: Enter and Space activate, arrows move focus only
  bool rtl = false;
  Str classes;
  Fn<void(Str value)> on_value_change;  // valid during the call only: copy it to keep it, e.g. [s](Str v) { s.set(String(v)); }
  void own() { value.own(); }  // component calls it: copies a String value (overlay::Controlled)
};

struct TabsListProps {
  TabsListVariant variant = TabsListVariant::Default;
  Str classes;
  Str label;
  bool loop = true;
};

struct TabsTriggerProps {
  Str value;
  bool disabled = false;
  Str classes;
};

struct TabsContentProps {
  Str value;
  Str classes;
};

namespace detail {

struct TabsContext {
  Str value;
  overlay::ControllableSetter<Str> set;
  Str base_id;
  Orientation orientation = Orientation::Horizontal;
  bool manual = false;
  bool rtl = false;
  bool operator==(const TabsContext& o) const {
    return value == o.value && set.own.index == o.set.own.index && set.own.gen == o.set.own.gen &&
           orientation == o.orientation && manual == o.manual && rtl == o.rtl;
  }
};
inline const Context<TabsContext> kTabsContext{};

struct TabsListContext {
  TabsContext tabs;
  TabsListVariant variant = TabsListVariant::Default;
  RovingCurrent current;
  bool operator==(const TabsListContext& o) const {
    return tabs == o.tabs && variant == o.variant && current.index == o.current.index && current.gen == o.current.gen;
  }
};
inline const Context<TabsListContext> kTabsListContext{};

inline Str tabs_state(bool active) { return active ? Str("active") : Str("inactive"); }

// IDREFs cannot contain whitespace. Hex encodes all bytes, including literal escape characters.
inline Str tabs_id(Str base, Str part, Str value) {
  usize n = base.len() + part.len() + value.len() * 2;
  if (!n) return {};
  char* id = alloc<char>(n);
  if (base.len()) memcpy(id, base.ptr, base.len());
  if (part.len()) memcpy(id + base.len(), part.ptr, part.len());
  char* out = id + base.len() + part.len();
  constexpr char hex[] = "0123456789abcdef";
  for (u8 byte : value) { *out++ = hex[byte >> 4]; *out++ = hex[byte & 15]; }
  return {id, n};
}

inline constexpr auto kTabsListClasses = class_literals::variants<kTabsListBase, kTabsListVariants>();
inline constexpr Str tabs_list_classes(TabsListVariant v) {
  return kTabsListClasses[(u32)v];
}

struct TriggerPress {
  TabsContext tabs;
  Str value;
};

inline Node* Tabs(const TabsProps& p) {
#if IW_DEBUG
  overlay_detail::check_fixed_value(p.value, bool(p.on_value_change),
                                    "Tabs: .value with no on_value_change drops every change; "
                                    "use .default_value for a starting value");
#endif
  overlay::Controllable<Str> value = overlay::use_controllable_state(p.value, p.default_value, p.on_value_change);
  detail::TabsContext c;
  c.value = value.value;
  c.set = value.set;
  c.base_id = use_id();
  c.orientation = p.orientation;
  c.manual = p.manual;
  c.rtl = p.rtl;
  Node* n = div(detail::merge(kTabs, p.classes), children())
                ->data("slot", "tabs")
                ->data("orientation", orientation_name(p.orientation));
  if (p.rtl) n->attr("dir", "rtl");
  return provide(detail::kTabsContext, c, n);
}

inline Node* TabsList(const TabsListProps& p) {
  const detail::TabsContext& t = use_context(detail::kTabsContext);
  auto current = use_ref(detail::RovingState{});
  static constexpr Str kVariantNames[] = {"default", "line"};
  Node* n = div(detail::merge(detail::tabs_list_classes(p.variant), p.classes), children())
                ->role("tablist")
                ->data("slot", "tabs-list")
                ->data("variant", kVariantNames[(u32)p.variant]);
  if (t.orientation != Orientation::Unset) n->aria("orientation", orientation_name(t.orientation));
  if (p.label.len()) n->aria("label", p.label);
  roving_group(n,
               {.group_slot = "tabs-list",
                .item_slot = "tabs-trigger",
                .active_state = "active",
                .orientation = t.orientation,
                .loop = p.loop,
                .rtl = t.rtl},
               current, false);
  return provide(detail::kTabsListContext, {t, p.variant, current}, n);
}

inline Node* TabsTrigger(const TabsTriggerProps& p) {
  const detail::TabsListContext& l = use_context(detail::kTabsListContext);
  const detail::TabsContext& t = l.tabs;
  Ref<Element*> self = use_ref<Element*>(nullptr);
  bool active = p.value.len() && t.value == p.value;
  Str state = detail::tabs_state(active);
  Str id = detail::tabs_id(t.base_id, "-trigger-", p.value);
  Str panel = detail::tabs_id(t.base_id, "-content-", p.value);
  Str value = str(p.value);
  detail::TriggerPress* press = alloc<detail::TriggerPress>(1);
  IW_NEW(press) detail::TriggerPress{t, value};
  auto select = [press] { press->tabs.set(press->value); };
  Node* n = el(Tag::Button, detail::merge(kTabsTrigger, p.classes), children())
                ->attr("type", "button")
                ->role("tab")
                ->attr("id", id)
                ->aria("controls", panel)
                ->aria("selected", active ? Str("true") : Str("false"))
                ->data("state", state)
                ->data("slot", "tabs-trigger");
  if (p.disabled) {
    n->data("disabled", "")->disabled();
  } else {
    Document* doc = document();
    bool manual = t.manual;
    n->on_pointer_down([doc, select, manual](Event& e) {
      if (e.button != platform::MouseButton::Left || (e.mods & platform::ModCtrl)) {
        e.prevent_default();
        return;
      }
      bool had_focus = doc->focus == e.current;
      focus(doc, e.current, false);
      if (manual || had_focus) select();  // otherwise the focus handler selected it
    })->on_key_down([select](Event& e) {
      if (e.target == e.current && (e.key == platform::Key::Enter || e.key == platform::Key::KpEnter ||
                                    e.key == platform::Key::Space)) {
        e.prevent_default();
        select();
      }
    });
    if (!manual) n->on_focus(select);
  }
  return roving_item(n, t.orientation, l.current, self, p.disabled);
}

inline Node* TabsContent(const TabsContentProps& p) {
  const detail::TabsContext& t = use_context(detail::kTabsContext);
  bool active = p.value.len() && t.value == p.value;
  Str id = detail::tabs_id(t.base_id, "-content-", p.value);
  Str tab = detail::tabs_id(t.base_id, "-trigger-", p.value);
  Node* n = div(detail::merge(kTabsContent, p.classes), active ? children() : Slice<const Node* const>{})
      ->role("tabpanel")
      ->data("slot", "tabs-content")
      ->data("state", detail::tabs_state(active))
      ->data("orientation", orientation_name(t.orientation))
      ->tab_index(0)
      ->attr("id", id)
      ->aria("labelledby", tab);
  if (!active) n->attr("hidden", "");
  return n;
}

}  // namespace detail

inline constexpr LibraryComponent<detail::Tabs> Tabs{};
inline constexpr LibraryComponent<detail::TabsList> TabsList{};
inline constexpr LibraryComponent<detail::TabsTrigger> TabsTrigger{};
inline constexpr LibraryComponent<detail::TabsContent> TabsContent{};

}  // namespace iw::ui::components
