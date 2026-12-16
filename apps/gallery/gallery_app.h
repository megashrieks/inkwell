#pragma once
// The gallery's app shell: the title bar (drawn by the gallery: see titlebar_demo.h) with back and
// forward and the theme switch, the sidebar of section links, the page area where the matched
// route's page shows (routes.h), and the frame statistics panel. The app (gallery.cpp) mounts it in
// a window; the tests mount it headlessly (GalleryProps::stats off: the panel reads the window's
// backend). Either way the Router (over routes::kTable) outlives the UI that renders it.
#include "routes.h"
#include "stats_panel.h"

namespace gallery {

// Extra root classes used by the input fixtures.
constexpr Str kRootLight = "bg-background text-foreground";

struct GalleryProps {
  AppWindow* app = nullptr;
  Router* router = nullptr;  // over routes::kTable
  art::Artwork* artwork = nullptr;  // native host owns it until unmount
  bool stats = true;
  bool operator==(const GalleryProps&) const = default;
};

// The pressed button follows the runtime even when another control changes the theme.
inline Node* ThemeChoice() {
  Theme* theme = use_theme();
  auto choice = [&](ThemeMode m, IconId ic, Str label, Str id) {
    bool on = theme->mode() == m;
    return Button({.variant = ButtonVariant::Ghost,
                   .size = ButtonSize::IconSm,
                   .classes = "size-7 data-[state=on]:bg-accent data-[state=on]:text-accent-foreground",
                   .on_click = [theme, m] { theme->set_mode(m); }},
                  icon("", ic))
        ->aria("label", label)
        ->aria("pressed", on ? Str("true") : Str("false"))
        ->data("state", on ? Str("on") : Str("off"))
        ->test_id(id);
  };
  return div("flex items-center gap-0.5",
                choice(ThemeMode::System, icons::Monitor, "System theme", "theme-system"),
                choice(ThemeMode::Light, icons::Sun, "Light theme", "theme-light"),
                choice(ThemeMode::Dark, icons::Moon, "Dark theme", "theme-dark"))
      ->role("group")
      ->aria("label", "Theme");
}

// A CAD app's toolbar as the window's title bar (swcad, the titlebar page's switch): the mark, file
// and edit buttons, the tools, the view and the theme; every control is the app's, the gaps between
// the groups move the window, and the window buttons take the toolbar's background and text colors.
inline Node* toolbar_button(IconId ic, Str label, bool pressed = false, Fn<void()> on_click = nullptr) {
  return Button({.variant = ButtonVariant::Ghost,
                 .size = ButtonSize::IconSm,
                 .classes = pressed ? Str("bg-sidebar-accent text-sidebar-accent-foreground") : Str(),
                 .on_click = on_click},
                icon("", ic))
      ->aria("label", label)
      ->aria("pressed", pressed ? Str("true") : Str("false"));
}

inline Node* GalleryToolbar() {
  StateHandle<u32> tool = use_state(0u);
  auto tool_button = [&](u32 i, IconId ic, Str label) {
    StateHandle<u32> t = tool;
    return toolbar_button(ic, label, tool.get() == i, [t, i] { t.set(i); });
  };
  auto plain = [&](IconId ic, Str label) {
    return Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::IconSm, .on_click = [] {}}, icon("", ic))
        ->aria("label", label);
  };
  return TitleBar({.classes = "h-11 gap-2.5 px-2.5 bg-sidebar text-sidebar-foreground border-sidebar-border"},
                  icon("size-5 shrink-0", icons::Box),
                  div("flex shrink-0 items-center gap-0.5", plain(icons::FilePlus, "New"), plain(icons::FolderOpen, "Open"),
                         plain(icons::Save, "Save"))
                      ->role("group")
                      ->aria("label", "File"),
                  div("flex shrink-0 items-center gap-0.5", plain(icons::Undo2, "Undo"), plain(icons::Redo2, "Redo"))
                      ->role("group")
                      ->aria("label", "Edit"),
                  div("min-w-4 flex-1"),
                  div("flex shrink-0 items-center gap-0.5",
                         tool_button(0, icons::MousePointer, "Select"), tool_button(1, icons::Pencil, "Sketch"),
                         tool_button(2, icons::Square, "Rectangle"), tool_button(3, icons::Circle, "Circle"),
                         tool_button(4, icons::Move, "Move"))
                      ->role("toolbar")
                      ->aria("label", "Tools")
                      ->test_id("tools"),
                  div("min-w-4 flex-1")->test_id("toolbar-gap"),
                  div("flex shrink-0 items-center gap-0.5", plain(icons::ZoomOut, "Zoom out"), plain(icons::ZoomIn, "Zoom in"))
                      ->role("group")
                      ->aria("label", "View"),
                  component(ThemeChoice));
}

// The window's title bar with the header's content: drawn by the gallery where the window has the
// app's title bar (WindowDesc::title_bar Auto: Windows and macOS), a plain header row under the
// system's. Empty space moves the window; the history and theme buttons stay the gallery's.
inline Node* GalleryTitleBar() {
  bool toolbar = use_context(kToolbarTitleBar).on;
  bool custom = use_window_frame().title_bar == platform::TitleBar::Custom;
  if (toolbar) return component(GalleryToolbar);
  return TitleBar({.classes = custom ? Str("h-12") : Str("h-14")},
                  div(custom ? Str("flex h-full min-w-0 flex-1 items-center gap-3 px-3") : Str("flex h-full min-w-0 flex-1 items-center gap-3 px-6"),
                         component(HistoryButtons), icon("size-5", icons::Layers), txt("text-base font-semibold", "inkwell"),
                         Badge({.variant = BadgeVariant::Secondary}, "inkwell ui gallery"), div("flex-1"),
                         txt("hidden text-sm text-muted-foreground md:block", "Tab moves the focus, the wheel scrolls"),
                         component(ThemeChoice)));
}

// The app shell around the routes: the header, the sidebar and the page area (routes.h), and the
// toasts' Toaster (toaster_demo.h).
inline Node* Gallery(const GalleryProps& p) {
  StateHandle<bool> toolbar = use_state(false);
  Node* shell = div("flex h-screen flex-col", component<GalleryTitleBar>(),
                       div("flex min-h-0 flex-1", component<Sidebar>(), component<PageArea>()),
                       p.stats ? component<StatsPanel>({p.app}) : nullptr, Toaster({}));
  if (p.artwork) shell = provide(art::kArtwork, p.artwork, shell);
  return RouterProvider(p.router, provide(kToolbarTitleBar, ToolbarTitleBar{toolbar.get(), toolbar}, shell));
}

}  // namespace gallery
