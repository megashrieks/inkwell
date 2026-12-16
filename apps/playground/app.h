#pragma once
// The playground's app shell: the header (back and forward, the DPI scale, the theme and its
// accent, the tool toggles), the sidebar of sections, the page area where the matched route's page
// shows, the dock (the inspector or the event log), the perf HUD and the inspector's box model
// overlay. The app (playground.cpp) mounts it in a window; the tests mount it headlessly. Either
// way the Router (over routes::kTable) and the Tools outlive the UI that renders them.
//
// Sections:
//   /                       the overview
//   /components/<name>      a component: its story with live prop controls, then its gallery page
//                           (every page of apps/gallery/routes.h, so components added there show
//                           up here with their examples), or a playground-only component's story
//                           (kExtraComponents)
//   /primitives/<name>      layout, typography, colors, icons, effects, transforms, motion,
//                           overlays, text inputs
//   /classes                the live utility class editor
#include "event_log.h"
#include "hud.h"
#include "primitives_interactive.h"
#include "primitives_layout.h"
#include "primitives_visual.h"
#include "story_index.h"

namespace playground {

// ---------------------------------------------------------------------------------------------
// Pages

// The gallery's nav item whose route has this path (the components section's pages).
inline const gallery::NavItem* find_component(Str path) {
  for (const gallery::NavItem& it : gallery::kNavItems)
    if (!it.route->index && it.route->path == path) return &it;
  return nullptr;
}

inline Node* NotFoundPage() {
  Str path = use_location().path;
  return page(div("flex flex-col items-start gap-3", icon("size-8 text-muted-foreground", icons::CircleHelp),
                         el(Tag::H2, "text-xl font-semibold tracking-tight", "Nothing here"),
                         el(Tag::P, "text-sm text-muted-foreground", fmt("No page at %.*s.", (int)path.len(), path.ptr)),
                         Link({.to = "/", .classes = button_classes(ButtonVariant::Outline, ButtonSize::Sm)}, "Overview")));
}

// A component: its story (live props), then its gallery page (the component's examples).
inline Node* ComponentPage() {
  Str name = use_params().get("*");
  const gallery::NavItem* item = find_component(name);
  if (!item) {
    const ExtraComponent* extra = find_extra_component(name);
    if (!extra) return component(NotFoundPage);
    return page(page_header(extra->title, "Change its props beside the preview."), component(find_story(name)))
        ->test_id("component-page");
  }
  PageFn story = find_story(name), second = second_story(name);
  return div("flex flex-col",
                page(page_header(item->route->title,
                                 story ? Str("Change its props beside the preview, then see the component's examples below.")
                                       : Str("the component's examples, from the gallery.")),
                     story ? component(story) : nullptr, second ? component(second) : nullptr),
                component(item->route->component)->key((u64)(uintptr_t)item->route))
      ->test_id("component-page");
}

struct SectionLink {
  Str to;
  Str title;
  Str description;
  IconId icon;
};
inline constexpr SectionLink kPrimitives[] = {
    {"/primitives/layout", "Layout", "Flex, grid, positioning, overflow, sticky.", icons::LayoutDashboard},
    {"/primitives/typography", "Typography", "Type scale, wrapping, ellipsis, clamping.", icons::Type},
    {"/primitives/colors", "Colors", "Theme tokens, the palette, modifiers.", icons::Palette},
    {"/primitives/icons", "Icons", "Every inkwell icons icon, searchable.", icons::Sparkles},
    {"/primitives/effects", "Effects", "Shadows, rings, radii, borders, blur.", icons::Square},
    {"/primitives/transforms", "Transforms", "Translate, rotate, scale, skew.", icons::Move},
    {"/primitives/motion", "Animation", "Transitions, keyframes, enter and exit.", icons::RotateCw},
    {"/primitives/overlays", "Overlay primitives", "Anchoring, layers, dismissal, focus.", icons::MessageSquare},
    {"/primitives/text-input", "Text input", "Selection, input methods, clipboard.", icons::TextCursorInput},
};

constexpr Str kSectionCard =
    "flex flex-col gap-2 rounded-xl border bg-card p-4 text-card-foreground shadow-xs transition-colors outline-none "
    "hover:bg-accent focus-visible:ring-[3px] focus-visible:ring-ring/50 [&_svg]:size-5 [&_svg]:text-muted-foreground";

inline Node* section_card(Str to, Str title, Str description, IconId ic, u32 key) {
  return Link({.to = to, .classes = kSectionCard}, icon("", ic), txt("text-sm font-semibold", title),
              txt("text-xs text-muted-foreground", description))
      ->key(key);
}

inline Node* HomePage() {
  u32 components = (u32)kExtraComponents.len;
  for (const gallery::NavItem& it : gallery::kNavItems) components += it.route->index ? 0 : 1;
  return page(page_header("inkwell playground",
                  "Everything the UI library offers in one place: components with live props, the primitives they "
                  "stand on, a live utility class editor, and tools to look inside (the header's buttons): an element "
                  "inspector, an event log, damage flashes and a perf HUD."),
      block("Components", fmt("%u pages of inkwell ui components.", components),
            div("grid gap-3 sm:grid-cols-2 lg:grid-cols-4",
                   map(Slice<const gallery::NavItem>(gallery::kNavItems, IW_COUNT(gallery::kNavItems)),
                          [&](const gallery::NavItem& it, u32 i) {
                            if (it.route->index) return (Node*)nullptr;
                            return section_card(fmt("/components/%.*s", (int)it.route->path.len(), it.route->path.ptr),
                                                it.route->title, find_story(it.route->path) ? Str("Live props and examples.") : Str("Examples."),
                                                it.icon, i);
                          }),
                   map(kExtraComponents, [&](const ExtraComponent& c, u32 i) {
                     return section_card(fmt("/components/%.*s", (int)c.path.len(), c.path.ptr), c.title, c.description, c.icon,
                                         IW_COUNT(gallery::kNavItems) + i);
                   }))),
      block("Primitives", "",
            div("grid gap-3 sm:grid-cols-2 lg:grid-cols-3",
                   map(Slice<const SectionLink>(kPrimitives, IW_COUNT(kPrimitives)), [&](const SectionLink& s, u32 i) {
                     return section_card(s.to, s.title, s.description, s.icon, i);
                   }))),
      block("Tools", "",
            div("grid gap-3 sm:grid-cols-2 lg:grid-cols-3",
                   section_card("/classes", "utility class editor", "Type classes, the element updates.", icons::CodeXml, 0))));
}

namespace routes {
inline constexpr Route Home = {.index = true, .component = HomePage, .title = "Overview"};
inline constexpr Route Component = {.path = "components/*", .component = ComponentPage, .title = "Component"};
inline constexpr Route Layout = {.path = "primitives/layout", .component = LayoutPage, .title = "Layout"};
inline constexpr Route Typography = {.path = "primitives/typography", .component = TypographyPage, .title = "Typography"};
inline constexpr Route Colors = {.path = "primitives/colors", .component = ColorsPage, .title = "Colors"};
inline constexpr Route Icons = {.path = "primitives/icons", .component = IconsPage, .title = "Icons"};
inline constexpr Route Effects = {.path = "primitives/effects", .component = EffectsPage, .title = "Effects"};
inline constexpr Route Transforms = {.path = "primitives/transforms", .component = TransformsPage, .title = "Transforms"};
inline constexpr Route Motion = {.path = "primitives/motion", .component = MotionPage, .title = "Motion"};
inline constexpr Route Overlays = {.path = "primitives/overlays", .component = OverlaysPage, .title = "Overlays"};
inline constexpr Route TextInputs = {.path = "primitives/text-input", .component = TextInputPage, .title = "Text input"};
inline constexpr Route Classes = {.path = "classes", .component = ClassEditorPage, .title = "Class editor"};
inline constexpr Route Missing = {.path = "*", .component = NotFoundPage, .title = "Not found"};
inline constexpr const Route* kTable[] = {&Home,    &Component, &Layout,     &Typography, &Colors,  &Icons,  &Effects,
                                          &Transforms, &Motion, &Overlays, &TextInputs, &Classes, &Missing};
}  // namespace routes

// ---------------------------------------------------------------------------------------------
// The shell

constexpr Str kNavHeading = "flex h-8 shrink-0 items-center px-2 pt-2 text-xs font-medium text-sidebar-foreground/70";

inline Node* Sidebar() {
  return el(Tag::Nav, "flex w-60 shrink-0 flex-col gap-1 overflow-auto border-r bg-sidebar p-2 text-sidebar-foreground",
               Link({.to = "/", .classes = gallery::kSidebarLink, .end = true}, icon("", icons::LayoutGrid), "Overview"),
               div(kNavHeading, "Components"),
               map(Slice<const gallery::NavItem>(gallery::kNavItems, IW_COUNT(gallery::kNavItems)),
                      [&](const gallery::NavItem& it) {
                        if (it.route->index) return (Node*)nullptr;
                        return Link({.to = fmt("/components/%.*s", (int)it.route->path.len(), it.route->path.ptr),
                                         .classes = gallery::kSidebarLink},
                                    icon("", it.icon), it.route->title)
                            ->key((u64)(uintptr_t)it.route);
                      }),
               map(kExtraComponents,
                      [&](const ExtraComponent& c) {
                        return Link({.to = fmt("/components/%.*s", (int)c.path.len(), c.path.ptr), .classes = gallery::kSidebarLink},
                                    icon("", c.icon), c.title)
                            ->key((u64)(uintptr_t)&c);
                      }),
               div(kNavHeading, "Primitives"),
               map(Slice<const SectionLink>(kPrimitives, IW_COUNT(kPrimitives)),
                      [&](const SectionLink& s, u32 i) {
                        return Link({.to = s.to, .classes = gallery::kSidebarLink}, icon("", s.icon), s.title)->key(i);
                      }),
               div(kNavHeading, "Tools"),
               Link({.to = "/classes", .classes = gallery::kSidebarLink}, icon("", icons::CodeXml), "Class editor"))
      ->aria("label", "Sections");
}

// Where the pages show: the scroll container whose offsets each history entry keeps.
inline Node* PageArea() {
  return el(Tag::Main, "min-h-0 min-w-0 flex-1 overflow-auto", Outlet())->test_id("page")->ref(use_scroll_restoration());
}

// A header toggle: an icon button marking itself pressed.
constexpr Str kHeaderToggle = "size-8 data-[state=on]:bg-accent data-[state=on]:text-accent-foreground";

inline Node* header_toggle(bool on, IconId ic, Str label, Str id, Fn<void()> click) {
  return Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::IconSm, .classes = kHeaderToggle, .on_click = click},
                icon("", ic))
      ->aria("label", label)
      ->attr("title", label)
      ->aria("pressed", on ? Str("true") : Str("false"))
      ->data("state", on ? Str("on") : Str("off"))
      ->test_id(id);
}

constexpr Str kScaleNames[] = {"auto", "1x", "1.25x", "1.5x", "2x"};
constexpr f32 kScales[] = {0, 1, 1.25f, 1.5f, 2};

// Accent themes: token overrides on the root (Theme::set_root_classes), whole class strings. Links
// take --primary-text, a step that reaches 4.5:1 on every Inkwell surface: 600, or 700 for green
// (green-600 is 4.38:1 on the light sidebar #E9EDDF), and 300 in dark mode.
struct Accent {
  Str name;
  Str classes;
};
inline constexpr Accent kAccents[] = {
    {"neutral", ""},
    {"blue", "[--primary:var(--color-blue-600)] [--primary-foreground:#fff] [--ring:var(--color-blue-400)] "
             "[--primary-text:var(--color-blue-600)] dark:[--primary:var(--color-blue-500)] "
             "dark:[--primary-text:var(--color-blue-300)]"},
    {"rose", "[--primary:var(--color-rose-600)] [--primary-foreground:#fff] [--ring:var(--color-rose-400)] "
             "[--primary-text:var(--color-rose-600)] dark:[--primary:var(--color-rose-500)] "
             "dark:[--primary-text:var(--color-rose-300)]"},
    {"green", "[--primary:var(--color-green-600)] [--primary-foreground:#fff] [--ring:var(--color-green-400)] "
              "[--primary-text:var(--color-green-700)] dark:[--primary:var(--color-green-500)] "
              "dark:[--primary-text:var(--color-green-300)]"},
};

struct ShellState {
  ThemeMode mode = ThemeMode::System;
  u32 accent = 0;
  bool operator==(const ShellState&) const = default;
};

inline Node* Header(const ToolProps& p) {
  Tools* t = p.tools;
  (void)use_signal(&t->shell);
  StateHandle<ShellState> st = use_state(ShellState{t->rt->theme.mode(), 0});
  auto theme = [&](ThemeMode m, IconId icon, Str label, Str id) {
    return header_toggle(st.get().mode == m, icon, label, id, [t, st, m] {
      st.update([m](ShellState& s) { s.mode = m; });
      t->rt->theme.set_mode(m);
    });
  };
  auto choice = [&](Str label, bool on, Str id, Fn<void()> click, u32 key) {
    return el(Tag::Button, kOption, label)
        ->key(key)
        ->attr("type", "button")
        ->aria("pressed", on ? Str("true") : Str("false"))
        ->data("state", on ? Str("on") : Str("off"))
        ->test_id(id)
        ->on_click(click);
  };
  Node* scale = div("hidden items-center gap-1 lg:flex", txt("text-xs text-muted-foreground", "DPI"),
                       repeat(IW_COUNT(kScales), [&](u32 i) {
                         return choice(kScaleNames[i], t->scale == kScales[i], fmt("scale-%u", i), [t, i] {
                           tools_set_scale(t, kScales[i]);
                         }, i);
                       }))
                    ->role("group")
                    ->aria("label", "DPI scale");
  Node* reset = t->scale > 0 ? Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm, .classes = "shrink-0 lg:hidden",
                                          .on_click = [t] { tools_set_scale(t, 0); }}, "Auto DPI")
                                   ->test_id("scale-reset") : nullptr;
  Node* accent = div("hidden items-center gap-1 xl:flex",
                        repeat(IW_COUNT(kAccents), [&](u32 i) {
                          return choice(kAccents[i].name, st.get().accent == i, fmt("accent-%u", i), [t, st, i] {
                            st.update([i](ShellState& s) { s.accent = i; });
                            t->rt->theme.set_root_classes(kAccents[i].classes);
                          }, i);
                        }))
                     ->role("group")
                     ->aria("label", "Accent");
  return el(
      Tag::Header, "flex h-14 shrink-0 items-center gap-3 border-b px-4", reset, component(gallery::HistoryButtons),
      icon("size-5", icons::Layers), txt("text-base font-semibold whitespace-nowrap", "inkwell playground"),
      div("flex-1"), scale, accent,
      div("flex items-center gap-0.5 rounded-lg border p-0.5", theme(ThemeMode::System, icons::Monitor, "System theme", "theme-system"),
             theme(ThemeMode::Light, icons::Sun, "Light theme", "theme-light"), theme(ThemeMode::Dark, icons::Moon, "Dark theme", "theme-dark"))
          ->role("group")
          ->aria("label", "Theme"),
      div("flex items-center gap-0.5 rounded-lg border p-0.5",
             header_toggle(t->dock && !t->dock_events, icons::Frame, "Inspector", "tool-inspector",
                           [t] { tools_set_dock(t, !(t->dock && !t->dock_events), false); }),
             header_toggle(t->dock && t->dock_events, icons::Keyboard, "Event log", "tool-events",
                           [t] { tools_set_dock(t, !(t->dock && t->dock_events), true); }),
             header_toggle(t->damage, icons::Zap, "Damage flashes", "tool-damage", [t] { tools_set_damage(t, !t->damage); }),
             header_toggle(t->hud, icons::Activity, "Perf HUD", "tool-hud", [t] { tools_set_hud(t, !t->hud); }))
          ->role("group")
          ->aria("label", "Tools"));
}

// The dock: the inspector or the event log, beside the page.
inline Node* Dock(const ToolProps& p) {
  Tools* t = p.tools;
  (void)use_signal(&t->shell);
  Ref<Element*> root = use_tool_root(t, t->dock);
  if (!t->dock) return nullptr;
  auto tab = [&](Str label, bool on, Str id, bool events) {
    return el(Tag::Button,
                 "h-7 rounded-md px-2.5 text-xs font-medium text-muted-foreground outline-none hover:text-foreground "
                 "focus-visible:ring-2 focus-visible:ring-ring/50 data-[state=active]:bg-background "
                 "data-[state=active]:text-foreground data-[state=active]:shadow-sm",
                 label)
        ->attr("type", "button")
        ->role("tab")
        ->aria("selected", on ? Str("true") : Str("false"))
        ->data("state", on ? Str("active") : Str("inactive"))
        ->test_id(id)
        ->on_click([t, events] { tools_set_dock(t, true, events); });
  };
  return el(Tag::Aside, "flex w-96 shrink-0 flex-col border-l bg-background",
               div("flex items-center gap-1 border-b p-2",
                      div("flex items-center gap-1 rounded-lg bg-muted p-1", tab("Inspector", !t->dock_events, "dock-inspector", false),
                             tab("Events", t->dock_events, "dock-events", true))
                          ->role("tablist"),
                      div("flex-1"),
                      Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::IconSm, .on_click = [t] { tools_set_dock(t, false, false); }},
                             icon("", icons::X))
                          ->aria("label", "Close the dock")),
               t->dock_events ? component(EventLogPanel, p) : component(InspectorPanel, p))
      ->ref(root)
      ->attr(kToolAttr, "dock")
      ->test_id("dock");
}

inline Node* HudSlot(const ToolProps& p) {
  (void)use_signal(&p.tools->shell);
  return p.tools->hud ? component(PerfHud, p) : nullptr;  // hud_signal renders it after every frame: it follows the dock
}

struct PlaygroundProps {
  Router* router = nullptr;  // over routes::kTable
  Tools* tools = nullptr;    // attached to the runtime that renders the playground
  gallery::art::Artwork* artwork = nullptr;
  bool operator==(const PlaygroundProps&) const = default;
};

inline Node* Playground(const PlaygroundProps& p) {
  ToolProps tp{p.tools};
  Node* shell = div("flex h-screen flex-col", component(Header, tp),
                       div("flex min-h-0 flex-1", component(Sidebar), component(PageArea), component(Dock, tp)), component(HudSlot, tp),
                       component(BoxModelOverlay, tp));
  if (p.artwork) shell = provide(gallery::art::kArtwork, p.artwork, shell);
  return RouterProvider(p.router, provide(kToolsContext, p.tools, shell));
}

}  // namespace playground
