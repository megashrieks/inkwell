#pragma once
// Responsive navigation. The caller owns desktop persistence and supplies the initial preference:
//   SidebarProvider({.default_open = saved, .on_open_change = save},
//                   Sidebar({.collapsible = SidebarCollapsible::Icon},
//                           SidebarMenu({}, SidebarMenuItem({}, SidebarMenuButton(//                               {.active = true, .label = "Inbox", .href = "/inbox"}, icon("", icons::Mail), "Inbox"))),
//                           SidebarRail({})),
//                   SidebarInset({}, SidebarTrigger({}), "Inbox contents"));
// With .open set the parent owns the desktop state: a toggle only calls on_open_change.
// Below md, Ctrl+B toggles the modal Sheet even from inside it, without changing the desktop preference.
// Mount one Sidebar per provider. A second panel is ignored (and diagnosed once per mount in debug).
#include "ui/components/common.h"
#include "ui/components/dialog.h"
#include "ui/components/input.h"
#include "ui/components/layout.h"
#include "ui/events.h"
#include "ui/icons.h"
#include "ui/router.h"
#include "ui/window.h"

namespace iw::ui::components {

enum class SidebarSide : u8 { Left, Right };
enum class SidebarVariant : u8 { Sidebar, Floating, Inset };
enum class SidebarCollapsible : u8 { Offcanvas, Icon, None };
struct SidebarProviderProps {
  bool default_open = true;
  overlay::Controlled<bool> open;  // set: controlled, the desktop panel follows it
  Fn<void(bool)> on_open_change;
  Str classes;
};
struct SidebarProps {
  SidebarSide side = SidebarSide::Left;
  SidebarVariant variant = SidebarVariant::Sidebar;
  SidebarCollapsible collapsible = SidebarCollapsible::Offcanvas;
  Str label = "Navigation";
  Str classes;
#if IW_DEBUG
  Site debug_site{__builtin_FILE(), __builtin_LINE(), __builtin_COLUMN()};
#endif
};
struct SidebarPartProps { Str classes; };

namespace detail {
struct SidebarConfig {
  u64 owner = 0;
  SidebarSide side{};
  SidebarVariant variant{};
  SidebarCollapsible mode = SidebarCollapsible::None;
  bool operator==(const SidebarConfig&) const = default;
};
struct SidebarLive {
  overlay::ControllableSetter<bool> desktop;  // the desktop preference: the parent's or the provider's
  StateHandle<bool> mobile_open;
  StateHandle<SidebarConfig> config;
  Ref<Element*> root;
  bool mobile;
#if IW_DEBUG
  Str provider_id;
#endif
};
struct SidebarContext {
  Ref<SidebarLive> live;
  u64 owner;
  Str id;
  bool open, enabled, mobile;
  // Both preferences (open is the one in effect): use_sidebar reports each, so a change to either
  // reaches its consumers.
  bool desktop_open, mobile_open;
  bool operator==(const SidebarContext& o) const {
    return live.index == o.live.index && live.gen == o.live.gen && owner == o.owner && open == o.open &&
           enabled == o.enabled && mobile == o.mobile && desktop_open == o.desktop_open && mobile_open == o.mobile_open;
  }
};
inline const Context<SidebarContext> kSidebarContext{};
inline const char* sidebar_diagnostic(const SidebarContext& c) {
  return c.live.ptr() ? nullptr
                      : "Sidebar part outside SidebarProvider: wrap the sidebar and trigger in SidebarProvider(ui, {...}, ...)";
}
inline const SidebarContext& sidebar_context() {
  const SidebarContext& c = use_context(kSidebarContext);
#if IW_DEBUG
  if (const char* m = sidebar_diagnostic(c)) IW_PANIC("%s", m);
#endif
  return c;
}
inline bool sidebar_desktop_open(const SidebarLive& p) { return p.desktop.current(); }
// The desktop preference: set when uncontrolled, then the callback (last: it may release the provider).
inline void sidebar_set_open(Ref<SidebarLive> live, bool next) {
  auto* p = live.ptr();
  if (!p) return;
  overlay::ControllableSetter<bool> set = p->desktop;
  set(next);
}
inline void sidebar_toggle(Ref<SidebarLive> live) {
  auto* p = live.ptr();
  if (!p || p->config.get().mode == SidebarCollapsible::None) return;
  if (p->mobile) {
    p->mobile_open.set(!p->mobile_open.get());
    return;
  }
  sidebar_set_open(live, !sidebar_desktop_open(*p));
}
inline auto sidebar_shortcut(Ref<SidebarLive> live) {
  return [live](Event& e) {
    if (e.prevented || e.repeat || e.key != platform::Key::B || e.mods != platform::ModCtrl) return;
    for (auto* el = e.target; el && el != e.current; el = el->parent) {
      const auto* slot = find_attr(el, "data-slot");
      if (slot && slot->value == "sidebar-provider") return;
      if (el->tag == Tag::Input || el->tag == Tag::TextArea) return;
      if (auto* a = find_attr(el, "contenteditable"); a && a->value != "false") return;
    }
    if (!live.ptr() || live.get().config.get().mode == SidebarCollapsible::None) return;
    e.prevent_default();
    sidebar_toggle(live);
  };
}
constexpr Str kSidebarVariants[] = {"sidebar", "floating", "inset"};
inline Element* sidebar_focus_control(Document* doc, Element* root, Element*& fallback) {
  for (auto* child = root->first; child; child = child->next) {
    if (const Attr* slot = find_attr(child, "data-slot")) {
      if (slot->value == "sidebar-provider") continue;
      if (slot->value == "sidebar-rail" || slot->value == "sidebar-trigger") {
        if (is_tabbable(child) && !is_inert(doc, child)) return child;
      }
    }
    // Shortcut repair must not land in an editor (Ctrl+B belongs to it).
    if (child->tag == Tag::Input || child->tag == Tag::TextArea) continue;
    if (auto* edit = find_attr(child, "contenteditable"); edit && edit->value != "false") continue;
    if (!fallback && is_tabbable(child) && !is_inert(doc, child)) fallback = child;
    if (auto* control = sidebar_focus_control(doc, child, fallback)) return control;
  }
  return nullptr;
}
inline void sidebar_restore_focus(Document* doc, Element* root) {
  Element* fallback = nullptr;
  auto* control = sidebar_focus_control(doc, root, fallback);
  focus(doc, control ? control : fallback ? fallback : root, last_input_keyboard(doc));
}
inline Node* sidebar_sheet_root() {
  const auto& c = sidebar_context();
  auto mobile_open = c.live.get().mobile_open;
  return dialog_root(kDialogContext, c.open, false, [mobile_open](bool open) { mobile_open.set(open); }, true, c.id);
}
}  // namespace detail

// The reference's useSidebar: the provider's state and controls, for custom triggers and parts.
struct SidebarHandle {
  Ref<detail::SidebarLive> live;
  bool open = false;         // the desktop panel is expanded (the preference, also while mobile)
  bool open_mobile = false;  // the mobile sheet is open
  bool mobile = false;       // below md with a collapsible Sidebar: the sheet stands in for the panel
  // Ctrl+B's action: the sheet while mobile, else the desktop preference (none without a collapsible Sidebar).
  void toggle() const { detail::sidebar_toggle(live); }
  void set_open(bool open) const { detail::sidebar_set_open(live, open); }
  void set_open_mobile(bool open) const {
    if (auto* p = live.ptr()) p->mobile_open.set(open);
  }
};
inline SidebarHandle use_sidebar() {
  const auto& c = detail::sidebar_context();
  SidebarHandle h;
  h.live = c.live;
  if (c.live.ptr()) {
    h.open = c.desktop_open;
    h.open_mobile = c.mobile_open;
    h.mobile = c.mobile;
  }
  return h;
}

namespace detail {

inline Node* SidebarProvider(const SidebarProviderProps& p) {
#if IW_DEBUG
  overlay_detail::check_fixed_value(p.open, bool(p.on_open_change),
                                    "SidebarProvider: .open with no on_open_change drops every change; "
                                    "use .default_open for a starting value");
#endif
  auto desktop = overlay::use_controllable_state(p.open, p.default_open, p.on_open_change);
  auto mobile_open = use_state(false);
  auto config = use_state(detail::SidebarConfig{});
  bool mobile = iw::ui::detail::use_below_md() && config.get().mode != SidebarCollapsible::None;
  use_layout_effect([mobile_open, mobile] {
    if (!mobile) mobile_open.set(false);
  }, mobile);
  auto live = use_ref(detail::SidebarLive{});
  auto root_ref = use_ref<Element*>(nullptr);
  live.set({desktop.set, mobile_open, config, root_ref, mobile});
  Str id = use_id();
#if IW_DEBUG
  live.get().provider_id = id;
#endif
  bool desktop_open = desktop.value;
  detail::SidebarContext c{live, config.get().owner, id, mobile ? mobile_open.get() : desktop_open,
                           config.get().mode != SidebarCollapsible::None, mobile, desktop_open, mobile_open.get()};
  bool inset = config.get().variant == SidebarVariant::Inset;
  auto* root = div(detail::merge("flex w-full data-[side=right]:flex-row-reverse "
                                        "data-[variant=inset]:bg-sidebar", p.classes), children())
                   ->ref(root_ref)->tab_index(-1)->data("slot", "sidebar-provider")
                   ->var("--sidebar-inset-margin", inset ? Str("calc(var(--spacing) * 2)") : Str("0px"))
                   ->var("--sidebar-inset-radius", inset ? Str("var(--radius-xl)") : Str("0px"))
                   ->var("--sidebar-inset-shadow-color", inset ? Str("#0000001a") : Str("transparent"))
                   ->data("side", config.get().side == SidebarSide::Right ? Str("right") : Str("left"))
                   ->data("variant", detail::kSidebarVariants[(u8)config.get().variant]);
  root->on_key_down(detail::sidebar_shortcut(live));
  return provide(detail::kSidebarContext, c, root);
}

inline Node* Sidebar(const SidebarProps& p) {
  const auto& c = detail::sidebar_context();
  if (!c.live.ptr()) return nullptr;
  auto panel = use_ref<Element*>(nullptr);
  u64 owner = (u64(panel.gen) << 32) | panel.index;
  auto config = c.live.get().config;
  // Claim once at commit, not on render or on each config change. A rejected mount owns no cleanup.
  use_layout_effect([live = c.live, owner
#if IW_DEBUG
                        , site = p.debug_site
#endif
  ]() -> Fn<void()> {
    if (!live.ptr()) return {};
    auto registration = live.get().config;
    if (registration.get().owner) {
#if IW_DEBUG
      Str id = live.get().provider_id;
      log_info("Sidebar: duplicate panel for provider %.*s at %s:%u; use a separate SidebarProvider",
               (int)id.len(), id.ptr, site.file, site.line);
#endif
      return {};
    }
    registration.set({.owner = owner});
    return [registration, owner] {
      if (registration.alive() && registration.get().owner == owner) registration.set({});
    };
  }, c.live);
  detail::SidebarConfig value{owner, p.side, p.variant, p.collapsible};
  use_layout_effect([config, value] {
    if (config.get().owner == value.owner) config.set(value);
  }, config, value);
  if (c.owner != owner) return nullptr;
  // Sample ownership before reconciliation removes the nav; resolve the destination after commit.
  if (c.mobile && panel.get() && (panel.get()->state & StateFocusWithin)) {
    use_layout_effect([doc = document(), root = c.live.get().root] {
      if (!doc->focus && root.get()) detail::sidebar_restore_focus(doc, root.get());
    });
  }
  if (c.mobile) {
    return component(detail::sidebar_sheet_root,
        components::SheetContent({.classes = "gap-0 bg-sidebar text-sidebar-foreground",
                                      .side = p.side == SidebarSide::Right ? SideRight : SideLeft,
                                      .on_key_down = detail::sidebar_shortcut(c.live)},
            components::SheetTitle({.classes = "sr-only"}, p.label),
            components::SheetDescription({.classes = "sr-only"}, "Sidebar navigation"),
            el(Tag::Nav, detail::merge("group/sidebar flex min-h-0 flex-1 flex-col", p.classes), children())
                ->aria("label", p.label)->data("slot", "sidebar")->data("state", "expanded")))->key("mobile");
  }
  bool expanded = c.open || p.collapsible == SidebarCollapsible::None;
  Str collapse = expanded ? Str("") : p.collapsible == SidebarCollapsible::Icon ? Str("icon") : Str("offcanvas");
  use_layout_effect([panel, doc = document()] {
    if (!doc->focus || is_focusable(doc->focus)) return;
    for (auto* el = doc->focus; el; el = el->parent) {
      if (el == panel.get()) {
        for (auto* root = el->parent; root; root = root->parent) {
          auto* slot = find_attr(root, "data-slot");
          if (!slot || slot->value != "sidebar-provider") continue;
          detail::sidebar_restore_focus(doc, root);
          break;
        }
        return;
      }
    }
  }, collapse);
  return el(Tag::Nav, detail::merge("group/sidebar relative flex w-64 shrink-0 flex-col bg-sidebar text-sidebar-foreground "
      "data-[collapsible=icon]:w-12 data-[collapsible=offcanvas]:w-2 "
      "data-[collapsible=offcanvas]:[&>*:not([data-slot=sidebar-rail])]:hidden "
      "data-[side=left]:border-r data-[side=right]:border-l border-sidebar-border "
      "data-[variant=floating]:m-2 data-[variant=floating]:rounded-none data-[variant=floating]:border "
      "data-[variant=floating]:shadow-sm data-[variant=inset]:border-0", p.classes), children())
      ->ref(panel)->attr("id", c.id)->aria("label", p.label)->data("slot", "sidebar")
      ->data("state", expanded ? Str("expanded") : Str("collapsed"))->data("collapsible", collapse)
      ->data("side", p.side == SidebarSide::Right ? Str("right") : Str("left"))
      ->data("variant", detail::kSidebarVariants[(u8)p.variant]);
}

inline Node* sidebar_control(const SidebarPartProps& p, bool rail) {
  const auto& c = sidebar_context();
  if (!c.enabled || (rail && c.mobile)) return nullptr;
  Str classes = rail ? Str("absolute inset-y-0 z-10 w-2 group-data-[side=left]/sidebar:right-0 "
                           "group-data-[side=right]/sidebar:left-0 hover:bg-sidebar-border focus-visible:ring-1 focus-visible:ring-sidebar-ring")
                     : Str("inline-flex size-7 items-center justify-center rounded-none hover:bg-sidebar-accent focus-visible:ring-1 focus-visible:ring-sidebar-ring");
  auto* n = el(Tag::Button, merge(classes, p.classes), rail ? nullptr : icon("size-4", icons::PanelLeft))
                ->attr("type", "button")->aria("expanded", c.open ? Str("true") : Str("false"))
                ->aria("label", rail ? Str("Toggle sidebar rail") : Str("Toggle sidebar"))
                ->data("slot", rail ? Str("sidebar-rail") : Str("sidebar-trigger"));
  if (!c.mobile || c.open) n->aria("controls", c.id);
  if (c.mobile) n->aria("haspopup", "dialog");
  return n->on_click([live = c.live] { sidebar_toggle(live); });
}
inline Node* SidebarTrigger(const SidebarPartProps& p) { return detail::sidebar_control(p, false); }
inline Node* SidebarRail(const SidebarPartProps& p) { return detail::sidebar_control(p, true); }

}  // namespace detail

inline constexpr LibraryComponent<detail::SidebarProvider> SidebarProvider{};
inline constexpr LibraryComponent<detail::Sidebar> Sidebar{};
inline constexpr LibraryComponent<detail::SidebarTrigger> SidebarTrigger{};
inline constexpr LibraryComponent<detail::SidebarRail> SidebarRail{};

template<typename... C> Node* SidebarHeader(const SidebarPartProps& p, C&&... children) {
  return el(Tag::Header, detail::merge("flex flex-col gap-2 p-2", p.classes),
               forward<C>(children)...)->data("slot", "sidebar-header");
}
template<typename... C> Node* SidebarContent(const SidebarPartProps& p, C&&... children) {
  return el(Tag::Div, detail::merge("flex min-h-0 flex-1 flex-col gap-2 overflow-auto group-data-[collapsible=icon]/sidebar:overflow-hidden", p.classes),
               forward<C>(children)...)->data("slot", "sidebar-content");
}
template<typename... C> Node* SidebarFooter(const SidebarPartProps& p, C&&... children) {
  return el(Tag::Footer, detail::merge("flex flex-col gap-2 p-2", p.classes),
               forward<C>(children)...)->data("slot", "sidebar-footer");
}
template<typename... C> Node* SidebarInset(const SidebarPartProps& p, C&&... children) {
  return el(Tag::Main, detail::merge("relative flex min-w-0 flex-1 flex-col bg-background "
      "m-[var(--sidebar-inset-margin,0px)] rounded-[var(--sidebar-inset-radius,0px)] "
      "shadow-sm shadow-[color:var(--sidebar-inset-shadow-color,transparent)]", p.classes),
      forward<C>(children)...)->data("slot", "sidebar-inset");
}
template<typename... C> Node* SidebarGroup(const SidebarPartProps& p, C&&... children) {
  return el(Tag::Div, detail::merge("relative flex w-full min-w-0 flex-col p-2", p.classes),
               forward<C>(children)...)->data("slot", "sidebar-group");
}
template<typename... C> Node* SidebarGroupLabel(const SidebarPartProps& p, C&&... children) {
  return el(Tag::Div, detail::merge("flex h-8 shrink-0 items-center rounded-none px-2 text-xs font-medium text-sidebar-foreground/70 group-data-[collapsible=icon]/sidebar:hidden", p.classes),
               forward<C>(children)...)->data("slot", "sidebar-group-label");
}
template<typename... C> Node* SidebarGroupContent(const SidebarPartProps& p, C&&... children) {
  return el(Tag::Div, detail::merge("w-full text-sm", p.classes),
               forward<C>(children)...)->data("slot", "sidebar-group-content");
}
template<typename... C> Node* SidebarMenu(const SidebarPartProps& p, C&&... children) {
  return el(Tag::Ul, detail::merge("flex w-full min-w-0 flex-col gap-1", p.classes),
               forward<C>(children)...)->data("slot", "sidebar-menu");
}
template<typename... C> Node* SidebarMenuItem(const SidebarPartProps& p, C&&... children) {
  return el(Tag::Li, detail::merge("group/menu-item relative", p.classes),
               forward<C>(children)...)->data("slot", "sidebar-menu-item");
}
template<typename... C> Node* SidebarMenuSub(const SidebarPartProps& p, C&&... children) {
  return el(Tag::Ul, detail::merge("mx-3.5 flex min-w-0 flex-col gap-1 border-s border-sidebar-border px-2.5 py-0.5 group-data-[collapsible=icon]/sidebar:hidden", p.classes),
               forward<C>(children)...)->data("slot", "sidebar-menu-sub");
}
template<typename... C> Node* SidebarMenuSubItem(const SidebarPartProps& p, C&&... children) {
  return el(Tag::Li, detail::merge("group/menu-sub-item relative", p.classes),
               forward<C>(children)...)->data("slot", "sidebar-menu-sub-item");
}
template<typename... C> Node* SidebarMenuBadge(const SidebarPartProps& p, C&&... children) {
  return el(Tag::Span, detail::merge("pointer-events-none absolute end-1 top-1 flex h-5 min-w-5 items-center justify-center rounded-none px-1 text-xs group-data-[collapsible=icon]/sidebar:hidden", p.classes),
               forward<C>(children)...)->data("slot", "sidebar-menu-badge");
}

inline constexpr Str kSidebarInput = "h-8 w-full bg-background shadow-none";
inline constexpr Str kSidebarSeparator = "mx-2 w-auto bg-sidebar-border";
inline constexpr Str kSidebarAction =
    "absolute flex aspect-square w-5 items-center justify-center rounded-none p-0 text-sidebar-foreground "
    "ring-sidebar-ring outline-hidden transition-transform hover:bg-sidebar-accent "
    "hover:text-sidebar-accent-foreground focus-visible:ring-1 [&>svg]:size-4 [&>svg]:shrink-0 "
    "after:absolute after:-inset-2 md:after:hidden group-data-[collapsible=icon]/sidebar:hidden";
inline constexpr Str kSidebarGroupAction = "top-3.5 end-3";
inline constexpr Str kSidebarMenuAction =
    "top-1.5 end-1 peer-hover/menu-button:text-sidebar-accent-foreground peer-data-[size=sm]/menu-button:top-1 "
    "peer-data-[size=default]/menu-button:top-1.5 peer-data-[size=lg]/menu-button:top-2.5";
// show_on_hover: hidden on desktop until the item is hovered or focused, or the action's menu is open.
inline constexpr Str kSidebarMenuActionOnHover =
    "peer-data-[active=true]/menu-button:text-sidebar-accent-foreground group-focus-within/menu-item:opacity-100 "
    "group-hover/menu-item:opacity-100 data-[state=open]:opacity-100 md:opacity-0";
inline constexpr Str kSidebarGroupActionClasses = class_literals::joined<kSidebarAction, kSidebarGroupAction>;
inline constexpr Str kSidebarMenuActionClasses = class_literals::joined<kSidebarAction, kSidebarMenuAction>;
inline constexpr Str kSidebarMenuActionOnHoverClasses =
    class_literals::joined<kSidebarAction, kSidebarMenuAction, kSidebarMenuActionOnHover>;

// A search field for the sidebar (Input with the sidebar's height and background).
inline Node* SidebarInput(const InputProps& p) {
  InputProps q = p;
  q.classes = detail::merge(kSidebarInput, p.classes);
  return Input(q)->data("slot", "sidebar-input");
}
inline Node* SidebarSeparator(const SidebarPartProps& p = {}) {
  return Separator({.classes = detail::merge(kSidebarSeparator, p.classes)})->data("slot", "sidebar-separator");
}

// A button in a group's header or beside a menu button (an icon, named by label).
struct SidebarActionProps {
  Str label;                   // aria-label (an icon-only action needs one)
  bool show_on_hover = false;  // SidebarMenuAction: shown on desktop while its item is hovered or focused
  Fn<void()> on_click;
  Str classes;
};
namespace detail {
template<typename... C> Node* sidebar_action(Str classes, Str slot, const SidebarActionProps& p, C&&... children) {
  Node* n = el(Tag::Button, merge(classes, p.classes), forward<C>(children)...)
                ->attr("type", "button")->data("slot", slot);
  if (p.label.len()) n->aria("label", p.label);
  if (p.on_click) n->on_click(p.on_click);
  return n;
}
}  // namespace detail
template<typename... C> Node* SidebarGroupAction(const SidebarActionProps& p, C&&... children) {
  return detail::sidebar_action(kSidebarGroupActionClasses, "sidebar-group-action", p, forward<C>(children)...);
}
template<typename... C> Node* SidebarMenuAction(const SidebarActionProps& p, C&&... children) {
  return detail::sidebar_action(p.show_on_hover ? kSidebarMenuActionOnHoverClasses : kSidebarMenuActionClasses,
                                "sidebar-menu-action", p, forward<C>(children)...);
}

enum class SidebarMenuButtonVariant : u8 { Default, Outline };
enum class SidebarMenuButtonSize : u8 { Sm, Default, Lg };
struct SidebarMenuButtonProps {
  SidebarMenuButtonVariant variant = SidebarMenuButtonVariant::Default;
  SidebarMenuButtonSize size = SidebarMenuButtonSize::Default;
  bool active = false;
  bool disabled = false;
  Str label;
  Str href;
  Fn<void()> on_click;
  Str classes;
};
namespace detail {
constexpr Str kSidebarButtonBase =
    "peer/menu-button flex w-full items-center gap-2 overflow-hidden rounded-none p-2 text-start outline-hidden ring-sidebar-ring "
    "group-data-[collapsible=icon]/sidebar:size-8 hover:bg-sidebar-accent hover:text-sidebar-accent-foreground "
    "focus-visible:ring-1 disabled:opacity-50 data-[active=true]:bg-sidebar-accent data-[active=true]:font-medium "
    "data-[active=true]:text-sidebar-accent-foreground [&>svg]:size-4 [&>svg]:shrink-0";
constexpr Str kSidebarButtonVariants[] = {"", "border border-sidebar-border bg-background"};
constexpr Str kSidebarButtonSizes[] = {"h-7 text-xs", "h-8 text-sm", "h-12 text-sm"};
constexpr auto kSidebarButtons = class_literals::variants<kSidebarButtonBase, kSidebarButtonVariants, kSidebarButtonSizes>();
constexpr Str kSidebarButtonSizeNames[] = {"sm", "default", "lg"};
constexpr Str kSidebarSubButtonBase =
    "flex h-7 min-w-0 -translate-x-px items-center gap-2 overflow-hidden rounded-none px-2 text-sidebar-foreground "
    "ring-sidebar-ring outline-hidden hover:bg-sidebar-accent hover:text-sidebar-accent-foreground "
    "focus-visible:ring-1 active:bg-sidebar-accent active:text-sidebar-accent-foreground disabled:pointer-events-none "
    "disabled:opacity-50 aria-disabled:pointer-events-none aria-disabled:opacity-50 [&>span:last-child]:truncate "
    "[&>svg]:size-4 [&>svg]:shrink-0 [&>svg]:text-sidebar-accent-foreground data-[active=true]:bg-sidebar-accent "
    "data-[active=true]:text-sidebar-accent-foreground group-data-[collapsible=icon]/sidebar:hidden";
constexpr Str kSidebarSubButtonSizes[] = {"text-xs", "text-sm"};
constexpr auto kSidebarSubButtons = class_literals::variants<kSidebarSubButtonBase, kSidebarSubButtonSizes>();
constexpr Str kSidebarSubButtonSizeNames[] = {"sm", "md"};
// A menu button or a sub-button: its classes, data-slot and data-size are literals (compared by view).
struct SidebarLinkProps : SidebarMenuButtonProps {
  Str base, slot, size_name;
  static constexpr bool memo_equal_keeps_references = true;
  bool operator==(const SidebarLinkProps& b) const {
    return variant == b.variant && size == b.size && active == b.active && disabled == b.disabled &&
           same_view(label, b.label) && same_view(href, b.href) && same_view(classes, b.classes) &&
           same_view(base, b.base) && same_view(slot, b.slot) && same_view(size_name, b.size_name) &&
           callbacks_equal(on_click, b.on_click);
  }
};
inline Node* sidebar_link(const SidebarLinkProps& p) {
  Navigator nav = use_navigate();
  Node* n = el(Tag::A, merge(p.base, p.classes), children())
                ->data("slot", p.slot)->data("size", p.size_name)->data("active", p.active ? Str("true") : Str("false"));
  if (p.label.len()) n->aria("label", p.label);
  if (p.active) n->aria("current", "page");
  if (p.disabled) return n->role("link")->aria("disabled", "true")->disabled();
  n->attr("href", p.href);
  // An explicit activation callback owns navigation. Otherwise follow the current router.
  if (p.on_click) n->on_click(p.on_click);
  else if (nav.router) n->on_click([nav](Event& e) {
    if (e.prevented) return;
    if (const Attr* href = find_attr(e.current, "href")) {
      e.prevent_default();
      nav(href->value);
    }
  });
  return n;
}
}  // namespace detail
namespace detail {
template<typename... C> Node* sidebar_button(const SidebarLinkProps& p, C&&... children) {
  if (p.href.len()) return component(sidebar_link, p, child_view(forward<C>(children))...);
  auto* n = el(Tag::Button, merge(p.base, p.classes), child_view(forward<C>(children))...)
                ->data("slot", p.slot)->data("size", p.size_name)->data("active", p.active ? Str("true") : Str("false"));
  n->attr("type", "button");
  if (p.label.len()) n->aria("label", p.label);
  if (p.disabled) n->disabled();
  else if (p.on_click) n->on_click(p.on_click);
  return n;
}
}  // namespace detail
template<typename... C> Node* SidebarMenuButton(const SidebarMenuButtonProps& p, C&&... children) {
  return detail::sidebar_button(detail::SidebarLinkProps{p, detail::kSidebarButtons[(u8)p.variant][(u8)p.size],
                                                             "sidebar-menu-button", detail::kSidebarButtonSizeNames[(u8)p.size]},
                                forward<C>(children)...);
}

// A link (with href; else a button) in a SidebarMenuSub, hidden while the sidebar is collapsed to icons.
enum class SidebarMenuSubButtonSize : u8 { Sm, Md };
struct SidebarMenuSubButtonProps {
  SidebarMenuSubButtonSize size = SidebarMenuSubButtonSize::Md;
  bool active = false;
  bool disabled = false;
  Str label;
  Str href;
  Fn<void()> on_click;
  Str classes;
};
template<typename... C> Node* SidebarMenuSubButton(const SidebarMenuSubButtonProps& p, C&&... children) {
  SidebarMenuButtonProps b{.active = p.active, .disabled = p.disabled, .label = p.label, .href = p.href,
                           .on_click = p.on_click, .classes = p.classes};
  return detail::sidebar_button(detail::SidebarLinkProps{b, detail::kSidebarSubButtons[(u8)p.size],
                                                             "sidebar-menu-sub-button", detail::kSidebarSubButtonSizeNames[(u8)p.size]},
                                forward<C>(children)...);
}
struct SidebarMenuSkeletonProps { bool show_icon = false; Str classes; };

namespace detail {

inline Node* SidebarMenuSkeleton(const SidebarMenuSkeletonProps& p) {
  return div(detail::merge("flex h-8 items-center gap-2 rounded-none px-2", p.classes),
                p.show_icon ? div("size-4 shrink-0 rounded-none bg-sidebar-accent") : nullptr,
                div("h-4 w-2/3 rounded-none bg-sidebar-accent"))->aria("hidden", "true")->data("slot", "sidebar-menu-skeleton");
}

}  // namespace detail

inline constexpr LibraryComponent<detail::SidebarMenuSkeleton> SidebarMenuSkeleton{};

}  // namespace iw::ui::components
