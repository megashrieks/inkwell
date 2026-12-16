#pragma once
// The window's title bar (TitleBar, ui/components/titlebar.h): the gallery draws its own at the
// top of the window (the history buttons, the theme, the window buttons). Its empty space moves
// the window, a double click maximizes it, the top edge resizes it, and on Windows 11 the maximize
// button shows the snap layouts. This page switches between the gallery's title bar and the
// system's, live, and to a CAD app's toolbar as the title bar (swcad's Electron window with
// titleBarStyle "hidden": the toolbar's gaps move the window, the buttons take its colors), drives
// the window (minimize, maximize, fullscreen: F11 too) and shows the state the bar follows: an
// inactive window dims the glyphs, a maximized one shows the restore button.
#include "example.h"

namespace gallery {

// The gallery's title bar: its header (false) or a toolbar (true, the switch on this page).
struct ToolbarTitleBar {
  bool on = false;
  StateHandle<bool> set;
  bool operator==(const ToolbarTitleBar& o) const { return on == o.on; }
};
inline const Context<ToolbarTitleBar> kToolbarTitleBar;

inline Node* window_state_row(Str name, bool on) {
  return div("flex items-center justify-between gap-4 py-2 text-sm", txt("text-muted-foreground", name),
                Badge({.variant = on ? BadgeVariant::Default : BadgeVariant::Outline}, on ? Str("yes") : Str("no")));
}

// The bar's look without being one (no window areas): the window buttons of a frame, under the
// pointer and pressed as the real ones.
inline Node* title_bar_preview(Str label, const platform::WindowFrame& f, Str classes = {}) {
  return example(label,
                 div(components::detail::merge(kTitleBar, classes), icon(kTitleBarIcon, icons::Layers),
                        txt(kTitleBarTitle, "inkwell gallery"), TitleBarButtons(f, {.interactive = false}))
                     ->data("active", f.active ? Str("true") : Str("false")));
}

inline platform::WindowFrame preview_frame(bool active, bool maximized, bool win10 = false) {
  platform::WindowFrame f;
  f.title_bar = platform::TitleBar::Custom;
  f.active = active;
  f.maximized = maximized;
  f.caption_buttons = win10 ? platform::CaptionButtons::Windows10 : platform::CaptionButtons::Windows11;
  return f;
}

inline Node* TitleBarDemo() {
  const platform::WindowFrame& f = use_window_frame();
  const ToolbarTitleBar& toolbar = use_context(kToolbarTitleBar);
  Document* doc = document();
  bool custom = f.title_bar == platform::TitleBar::Custom;
  auto command = [doc](WindowCommand c) { return [doc, c] { window_command(doc, c); }; };
  StateHandle<bool> set_toolbar = toolbar.set;
  TitleBarInsets in = title_bar_insets(f);
  return div(
      kExampleList,
      div("flex flex-col gap-3",
             div("flex items-center gap-3",
                    Switch({.checked = custom,
                                .id = "titlebar-app",
                                .on_checked_change =
                                    [doc](bool on) {
                                      window_command(doc, on ? WindowCommand::AppTitleBar : WindowCommand::SystemTitleBar);
                                    }}),
                    Label({.for_id = "titlebar-app"}, "Draw the title bar")),
             div("flex items-center gap-3",
                    Switch({.checked = toolbar.on,
                                .id = "titlebar-toolbar",
                                .on_checked_change = [set_toolbar](bool on) { set_toolbar.set(on); }}),
                    Label({.for_id = "titlebar-toolbar"}, "The toolbar is the title bar"))),
      div("flex flex-wrap gap-2",
             Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm, .on_click = command(WindowCommand::Minimize)},
                    icon("", icons::Minus), "Minimize"),
             Button({.variant = ButtonVariant::Outline,
                     .size = ButtonSize::Sm,
                     .on_click = command(f.maximized ? WindowCommand::Restore : WindowCommand::Maximize)},
                    icon("", f.maximized ? icons::Copy : icons::Square), f.maximized ? Str("Restore") : Str("Maximize")),
             Button({.variant = ButtonVariant::Outline,
                     .size = ButtonSize::Sm,
                     .on_click = command(f.fullscreen ? WindowCommand::ExitFullscreen : WindowCommand::Fullscreen)},
                    icon("", f.fullscreen ? icons::Shrink : icons::Expand),
                    f.fullscreen ? Str("Exit fullscreen") : Str("Fullscreen"))),
      div("w-full max-w-sm", window_state_row("The gallery's title bar", custom),
             window_state_row("Active", f.active), window_state_row("Maximized", f.maximized),
             window_state_row("Fullscreen", f.fullscreen),
             div("flex items-center justify-between gap-4 py-2 text-sm",
                    txt("text-muted-foreground", "--titlebar-inset-start / end"),
                    txt("font-mono text-xs", fmt("%gpx / %gpx", (f64)in.start, (f64)in.end))))
          ->test_id("window-state"),
      div("grid max-w-xl gap-10", title_bar_preview("Windows 11", preview_frame(true, false)),
             title_bar_preview("Windows 11, inactive and maximized", preview_frame(false, true)),
             title_bar_preview("Windows 10", preview_frame(true, false, true)),
             title_bar_preview("A dark toolbar's colors", preview_frame(true, false),
                               "dark bg-zinc-900 text-zinc-100 border-zinc-800")));
}

}  // namespace gallery
