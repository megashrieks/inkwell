#pragma once
// TitleBar: a window title bar drawn by the UI. The bar is the app's to style (any classes,
// any children: tabs, a toolbar, a command search) and the window buttons look and behave like the
// system's own. What takes input stays the app's, the rest of the bar moves the window (the gaps
// between the app's controls too; a double click maximizes it).
//
//   platform::WindowDesc d = {.title = "Files", .title_bar = platform::TitleBar::Auto};
//   app.open(d);  // Auto: the app's title bar on Windows and macOS, the system's on Linux
//   ...
//   TitleBar({.title = "Files", .icon = icons::Folder},
//            Tabs(tabs_props), div("flex-1"), search_box)
//   // The app's toolbar is the title bar (no title), in the toolbar's colors: the window buttons
//   // take them (Electron's titleBarOverlay color and symbolColor follow the bar by themselves).
//   TitleBar({.classes = "h-9 gap-2 px-2 bg-sidebar text-sidebar-foreground"},
//            file_menu, div("flex-1"), tool_group, div("flex-1"), view_group)
//
// The window buttons (Windows; X11 with the app's title bar) replicate the system's caption
// buttons, the values of Chromium's (chrome/browser/ui/views/frame/windows_caption_button.cc,
// native_chrome_color_mixer_win.cc) checked against the system's (tools/caption_compare.cpp):
//   - Windows 11 or 10's (WindowFrame::caption_buttons): 47 px wide (11, as the system's measure at
//     100% and 150%) or 46 (10), the bar's height, glyphs from Segoe Fluent Icons or Segoe MDL2
//     Assets 10 px square (icons::CaptionMinimize...; vector stand-ins without the font).
//   - Colors: the bar's background shows through and the glyphs take its text color (Electron's
//     color and symbolColor), or button_color and symbol_color. Under the pointer a button's
//     background is the glyph color at 0x1A (pressed: 0x33), fading in over 150 ms; the close
//     button turns red with a white glyph (Windows 11: #C42B1C, 10: #E81123; pressed at 0x98).
//   - An inactive window dims the glyphs to 0x66 (40%) but the hovered or pressed button's.
//     The first activation sets full opacity immediately; later focus changes fade over 150 ms.
//   - High contrast: the system's colors (WindowFrame::contrast_*), hover in its highlight.
//   - Right to left (dir="rtl" on an ancestor): the bar mirrors (a right to left flex row), the buttons at
//     its start (the left), close first; the insets are logical (the end is the left then).
//   - They take no focus (the system's do not; Alt+Space opens the system menu) and leave the focus
//     where it was; their clicks ask the host through window_command.
// On macOS the system's traffic lights stay and the bar leaves them room. With the system's title
// bar (WindowFrame::title_bar System) the bar is a plain row of the app's content: no title, icon
// or window buttons, which the system's bar has.
//
// Insets: the bar sets --titlebar-inset-start and --titlebar-inset-end (px) to the room the
// window buttons take at either end (macOS's traffic lights at the start, Windows' buttons at the
// end, 0 in fullscreen and with the system's title bar), like CSS's env(titlebar-area-x) and
// env(titlebar-area-width). The bar's own children keep out of their way by themselves (spacers
// that wide at either end); content laid over the bar otherwise reads them
// (pe-[var(--titlebar-inset-end)]), and title_bar_insets gives the numbers in C++. They follow
// maximize, fullscreen and the system's buttons moving (logical px: a DPI change keeps them).
//
// It reads the window's state (ui/window.h use_window_frame) and declares the window's areas from
// its layout (use_window_areas): the bar is the Caption, the window buttons are Minimize, Maximize
// and Close (Windows 11 shows its snap layouts over Maximize), the icon is the system menu on
// Windows; the elements of the app's content that take input are Client by themselves.
#include "ui/components/common.h"
#include "ui/icons.h"
#include "ui/window.h"

namespace iw::ui::components {

struct TitleBarProps {
  Str title;                  // shown at the start (the app's title bar only)
  IconId icon = icons::None;  // the app's icon before the title; on Windows a click shows the system menu
  Str classes;                // merged last (cn): the height (h-10), the background, the border, padding
  Color button_color;         // the window buttons' background; alpha 0: the bar's shows through
  Color symbol_color;         // their glyphs; alpha 0: the bar's text color
  bool operator==(const TitleBarProps& o) const {
    return detail::same_view(title, o.title) && icon == o.icon && detail::same_view(classes, o.classes) &&
           button_color == o.button_color && symbol_color == o.symbol_color;
  }
};

// The room the window buttons take at either end of an app's title bar, logical px (what the
// --titlebar-inset-* variables say).
struct TitleBarInsets {
  f32 start = 0, end = 0;
  bool operator==(const TitleBarInsets&) const = default;
};
inline f32 title_bar_button_width(const platform::WindowFrame& f) {
  return f.caption_buttons == platform::CaptionButtons::Windows10 ? 46 : 47;
}
inline TitleBarInsets title_bar_insets(const platform::WindowFrame& f) {
  TitleBarInsets in;
  if (f.title_bar != platform::TitleBar::Custom || f.fullscreen) return in;
  if (!f.system_buttons.empty())
    in.start = f.system_buttons.x1 + 8;
  else
    in.end = 3 * title_bar_button_width(f);
  return in;
}

constexpr Str kTitleBar =
    "group/titlebar relative flex h-10 w-full shrink-0 items-center border-b bg-background text-foreground select-none";
constexpr Str kTitleBarInsetStart = "h-full w-[var(--titlebar-inset-start)] shrink-0";
constexpr Str kTitleBarInsetEnd = "h-full w-[var(--titlebar-inset-end)] shrink-0";
constexpr Str kTitleBarIcon = "ms-3 size-4 shrink-0";
constexpr Str kTitleBarTitle =
    "min-w-0 shrink truncate px-3 text-sm group-data-[active=false]/titlebar:text-muted-foreground";
inline constexpr Str kTitleBarButtons =
    "absolute inset-y-0 right-0 flex items-stretch rtl:right-auto rtl:left-0";
// The system's caption buttons: Windows 11 (47 px, close #C42B1C) and Windows 10 (46 px, #E81123).
inline constexpr Str kTitleBarButton =
    "group/caption flex w-[47px] items-center justify-center outline-none transition-colors duration-150 ease-out "
    "hover:bg-current/10 active:bg-current/20";
inline constexpr Str kTitleBarClose =
    "group/caption flex w-[47px] items-center justify-center outline-none transition-colors duration-150 ease-out "
    "hover:bg-[#c42b1c] hover:text-white active:bg-[#c42b1c]/60 active:text-white";
inline constexpr Str kTitleBarButton10 =
    "group/caption flex w-[46px] items-center justify-center outline-none transition-colors duration-150 ease-out "
    "hover:bg-current/10 active:bg-current/20";
inline constexpr Str kTitleBarClose10 =
    "group/caption flex w-[46px] items-center justify-center outline-none transition-colors duration-150 ease-out "
    "hover:bg-[#e81123] hover:text-white active:bg-[#e81123]/60 active:text-white";
constexpr Str kTitleBarGlyph = "size-[10px] shrink-0 transition-opacity duration-150 ease-out";
constexpr Str kTitleBarGlyphInactive =
    "size-[10px] shrink-0 opacity-40 transition-opacity duration-150 ease-out group-hover/caption:opacity-100 "
    "group-active/caption:opacity-100";
// Windows 10: the frame's top border went with the system's title bar (WindowFrame::top_border).
constexpr Str kTitleBarTopBorder = "pointer-events-none absolute inset-x-0 top-0 h-[var(--titlebar-top-border)] bg-border";
constexpr Str kTitleBarTopBorderColor =
    "pointer-events-none absolute inset-x-0 top-0 h-[var(--titlebar-top-border)] bg-[var(--titlebar-top-border-color)]";

namespace detail {

inline constexpr Str kCaptionStripBg[] = {"", "bg-[var(--caption-bg)]"};
inline constexpr Str kCaptionStripFg[] = {"", "text-[color:var(--caption-fg)]"};
inline constexpr auto kCaptionStrips = class_literals::variants<kTitleBarButtons, kCaptionStripBg, kCaptionStripFg>();
inline constexpr Str kCaptionContrast =
    "hover:bg-[var(--caption-highlight)] hover:text-[color:var(--caption-highlight-text)] "
    "active:bg-[var(--caption-highlight)] active:text-[color:var(--caption-highlight-text)]";
inline constexpr Str kCaptionContrastButtons[] = {
    class_literals::joined<kTitleBarButton, kCaptionContrast>, class_literals::joined<kTitleBarButton10, kCaptionContrast>};
inline constexpr Str kCaptionContrastClose[] = {
    class_literals::joined<kTitleBarClose, kCaptionContrast>, class_literals::joined<kTitleBarClose10, kCaptionContrast>};

// A window button: no focus on press, its area for the platform (interactive), the command on click.
inline Node* title_bar_button(Str classes, Str glyph_classes, platform::HitArea area, WindowCommand cmd,
                              IconId glyph, Str label, bool interactive, bool snap, Site site = Site()) {
  Ref<Element*> control = use_ref<Element*>(nullptr, site);
  if (snap) {
    // The cloaked frame may have painted this button and its glyph in inactive colors.
    if (Element* el = control.get()) {
      mark_dirty(el, DirtyStyle | DirtySnapTransitions);
      if (el->first) mark_dirty(el->first, DirtyStyle | DirtySnapTransitions);
    }
  }
  Node* b = div(classes, icon(glyph_classes, glyph))->role("button")->aria("label", label)->ref(control);
  if (!interactive) return b;
  Document* doc = document();
  return b->window_area(area)
      ->on_pointer_down([](Event& e) { e.prevent_default(); })
      ->on_click([doc, cmd] { window_command(doc, cmd); });
}

}  // namespace detail

struct TitleBarButtonsProps {
  Color button_color;       // as TitleBarProps::button_color
  Color symbol_color;       // as TitleBarProps::symbol_color
  bool interactive = true;  // false: their look only (no window areas, no commands), for previews
};

// The window buttons of frame f (the system's look, see above), as TitleBar shows them at its end.
inline Node* TitleBarButtons(const platform::WindowFrame& f, const TitleBarButtonsProps& p, Site site = Site()) {
  HookScope scope(site);
  Ref<bool> seen_active = use_ref(false);
  bool snap = f.active && !seen_active.get();
  if (snap) seen_active.set(true);
  Str glyph = f.active ? kTitleBarGlyph : kTitleBarGlyphInactive;
  bool win10 = f.caption_buttons == platform::CaptionButtons::Windows10;
  Str button = win10 ? kTitleBarButton10 : kTitleBarButton;
  Str close = win10 ? kTitleBarClose10 : kTitleBarClose;
  Color bg = p.button_color, fg = p.symbol_color;
  if (f.contrast_caption.a) {  // high contrast: the system's colors, the highlight under the pointer
    bg = f.contrast_caption;
    fg = f.contrast_caption_text;
    button = detail::kCaptionContrastButtons[win10];
    close = detail::kCaptionContrastClose[win10];
  }
  Str strip = detail::kCaptionStrips[bg.a != 0][fg.a != 0];
  IconId base = win10 ? icons::Caption10Minimize : icons::CaptionMinimize;
  using platform::HitArea;
  Node* buttons = div(strip,
                detail::title_bar_button(button, glyph, HitArea::Minimize, WindowCommand::Minimize, base,
                                         "Minimize", p.interactive, snap),
                detail::title_bar_button(button, glyph, HitArea::Maximize,
                                         f.maximized ? WindowCommand::Restore : WindowCommand::Maximize,
                                         base + (f.maximized ? 2 : 1), f.maximized ? Str("Restore") : Str("Maximize"),
                                         p.interactive, snap),
                detail::title_bar_button(close, glyph, HitArea::Close, WindowCommand::Close, base + 3, "Close",
                                         p.interactive, snap))
      ->role("group")
      ->aria("label", "Window");
  if (bg.a) buttons->var("--caption-bg", fmt("#%02x%02x%02x%02x", bg.r, bg.g, bg.b, bg.a));
  if (fg.a) buttons->var("--caption-fg", fmt("#%02x%02x%02x%02x", fg.r, fg.g, fg.b, fg.a));
  if (f.contrast_caption.a) {
    Color h = f.contrast_highlight, t = f.contrast_highlight_text;
    buttons->var("--caption-highlight", fmt("#%02x%02x%02x", h.r, h.g, h.b))
        ->var("--caption-highlight-text", fmt("#%02x%02x%02x", t.r, t.g, t.b));
  }
  return buttons;
}

namespace detail {

inline Node* TitleBar(const TitleBarProps& p) {
  const platform::WindowFrame& f = use_window_frame();
  Ref<Element*> areas = use_window_areas();
  bool custom = f.title_bar == platform::TitleBar::Custom;
  TitleBarInsets in = title_bar_insets(f);
  Node* start = in.start > 0 ? div(kTitleBarInsetStart) : nullptr;
  Node* end = in.end > 0 ? div(kTitleBarInsetEnd) : nullptr;
  Node* icon_node = custom && p.icon ? icon(kTitleBarIcon, p.icon)->window_area(platform::HitArea::SystemMenu) : nullptr;
  Node* title = custom && p.title.len() ? txt(kTitleBarTitle, p.title) : nullptr;
  Node* controls = custom && !f.fullscreen && f.system_buttons.empty()
                       ? TitleBarButtons(f, {.button_color = p.button_color, .symbol_color = p.symbol_color})
                       : nullptr;
  Node* top = nullptr;
  if (custom && f.top_border > 0) {
    Color c = f.top_border_color;
    top = (c.a ? div(kTitleBarTopBorderColor)->var("--titlebar-top-border-color", fmt("#%02x%02x%02x", c.r, c.g, c.b))
               : div(kTitleBarTopBorder))
              ->var("--titlebar-top-border", fmt("%gpx", (f64)f.top_border));
  }
  Node* bar = el(Tag::Header, detail::merge(kTitleBar, p.classes), start, icon_node, title, children(), end,
                    controls, top)
                  ->data("slot", "titlebar")
                  ->data("active", f.active ? Str("true") : Str("false"))
                  ->data("maximized", f.maximized ? Str("true") : Str("false"))
                  ->var("--titlebar-inset-start", fmt("%gpx", (f64)in.start))
                  ->var("--titlebar-inset-end", fmt("%gpx", (f64)in.end))
                  ->ref(areas);
  if (custom) bar->window_area(platform::HitArea::Caption);
  return bar;
}

}  // namespace detail

inline constexpr LibraryComponent<detail::TitleBar> TitleBar{};

}  // namespace iw::ui::components
