#pragma once
// Platform layer: windows, input events, frame scheduling, event loop, clipboard, input methods,
// drag and drop, file dialogs and shell utilities.
// The loop sleeps when idle: frames run only when requested (window_request_frame*) or when the
// OS needs a repaint, so an idle app uses 0% CPU. Heavy OS subsystems start on first use (OLE and
// COM on Windows, the X input method), so startup does not pay for them.
#include "base/base.h"

namespace iw::platform {

enum class Key : u16 {
  Unknown,
  A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
  Num0, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,
  F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
  F13, F14, F15, F16, F17, F18, F19, F20, F21, F22, F23, F24,
  Escape, Enter, Tab, Backspace, Insert, Delete,
  Left, Right, Up, Down, PageUp, PageDown, Home, End,
  Space, CapsLock, ScrollLock, NumLock, PrintScreen, Pause, Menu,
  Shift, Control, Alt, Super,
  Minus, Equal, LeftBracket, RightBracket, Backslash, Semicolon, Apostrophe, Comma, Period, Slash, Grave,
  Kp0, Kp1, Kp2, Kp3, Kp4, Kp5, Kp6, Kp7, Kp8, Kp9,
  KpDecimal, KpDivide, KpMultiply, KpSubtract, KpAdd, KpEnter,
  Count
};

enum Mod : u8 { ModShift = 1, ModCtrl = 2, ModAlt = 4, ModSuper = 8 };

enum class MouseButton : u8 { None, Left, Right, Middle, X1, X2 };

// What produced a pointer event (Event::pointer): touch and pen input arrives on the same
// MouseMove, MouseDown, MouseUp, MouseCancel and MouseLeave events as the mouse, so code written
// for the mouse works with them unchanged.
enum class PointerType : u8 { Mouse, Touch, Pen };
// Pen state bits (PointerInfo::pen).
enum PenBits : u8 {
  PenBarrel = 1,    // the barrel button is held (its press is MouseButton::Right)
  PenEraser = 2,    // the eraser end touches the surface
  PenInverted = 4,  // the pen is upside down (the eraser end hovers)
};
// The pointer behind a pointer event. id 0 is the mouse; touch contacts and pens have nonzero ids,
// stable from their MouseDown to their MouseUp or MouseCancel (an id may be reused afterwards).
// Several touch contacts can be down at once (multi-touch): each one's events carry its id.
// A touch contact has no hover: its MouseDown comes at the first contact (with no MouseMove
// before it), its MouseMove only while in contact, then its MouseUp and a MouseLeave. A pen
// hovering in range sends MouseMove with button None like a mouse, and MouseLeave out of range.
//
//   case EventKind::MouseDown:
//     if (e.pointer.type == PointerType::Pen) begin_stroke(e.pointer.id, e.pos, e.pointer.pressure);
struct PointerInfo {
  u32 id = 0;
  PointerType type = PointerType::Mouse;
  u8 pen = 0;         // PenBits
  f32 pressure = 0;   // 0..1: the pen's (0 hovering), 0.5 for touch without pressure data, 0 for the mouse
  V2 tilt;            // pen tilt in degrees from the vertical, -90..90 (+x to the right, +y towards the user)
};

enum class EventKind : u8 {
  KeyDown,
  KeyUp,
  // codepoint (text: its UTF-8): committed text input, typed or from an input method, one event
  // per code point (control characters are delivered as keys only).
  Text,
  MouseMove,
  MouseDown,
  MouseUp,
  // The buttons held went without a release (another window took the mouse capture: a modal
  // dialog, a system drag; for a touch contact or a pen: the system took it over, an edge swipe or
  // palm rejection): the press ends, nothing clicks. pos: the last pointer position. Hosts
  // pass it on like MouseUp (ui::events_handle ends the press with PointerCancel); a switch over
  // EventKind without a case for it warns at compile time (-Wswitch).
  //   case EventKind::MouseUp:
  //   case EventKind::MouseCancel: rt.input(e); break;  // not a release: no click, drags revert
  MouseCancel,
  Wheel,
  MouseLeave,
  Resize,      // window_size_px changed
  Scale,       // window_scale changed (moved to a monitor with a different DPI)
  FocusIn,
  FocusOut,
  Close,       // the user asked to close; call window_destroy to accept
  Expose,      // the OS lost the window contents: repaint everything
  // Input method composition (Japanese, Chinese, Korean...): the preedit shows at the caret but is
  // not part of the document until committed. Keys the input method uses while composing send no
  // KeyDown (Enter commits the composition, it does not insert a line break).
  CompositionStart,   // composing begins (at the caret)
  CompositionUpdate,  // text: the whole preedit (may be empty); caret: byte offset; segments
  // composing ended: remove the preedit. text: what it committed (empty: cancelled), which then
  // follows as Text events, one per code point.
  CompositionEnd,
  // Drag and drop onto a window made a drop target (window_set_drop_target). DragEnter and
  // DragOver ask the app what a drop at pos would do: answer with window_set_drop_effect.
  DragEnter,   // pos, mods, formats offered, effects the source allows
  DragOver,    // the pointer moved or the modifiers changed
  DragLeave,   // the drag left the window or was cancelled
  Drop,        // data: what was dropped; window_set_drop_effect tells the source what was done
  // window_visible changed: the window was minimized or restored, or (while occlusion is tracked:
  // window_track_occlusion) covered by other windows, uncovered, moved to another virtual desktop.
  Visibility,
  // The system's appearance changed (dark or light, accent color, contrast, reduced motion):
  // system_theme() has the new one. Every shown window gets it.
  SystemTheme,
  // The window was maximized, restored, minimized, became active or inactive, or entered or left
  // fullscreen: window_frame() has its new state (a title bar drawn by the app follows it).
  WindowState,
  // The user's session ends (sign-out, restart, shutdown); every shown window gets it. The system
  // may end the process as soon as the handler returns, with no Close and without run() returning,
  // so save what the next start needs in the handler itself, synchronously:
  //   case EventKind::EndSession: settings_save(path, state); break;  // on disk before the system goes on
  // Windows (WM_ENDSESSION) only for now; other systems do not send it yet.
  EndSession,
};

// Styles of the clauses of a composition, for drawing the preedit the way the input method means.
enum class ImeStyle : u8 {
  Input,      // typed, not converted yet (thin underline)
  Converted,  // converted (thin underline)
  Target,     // the clause being converted or chosen from candidates (thick underline or highlight)
};

// A run of the preedit with one style: byte offsets into Event::text.
struct ImeSegment {
  u32 start = 0, end = 0;
  ImeStyle style = ImeStyle::Input;
};

// Data formats of the clipboard and drag and drop (bits).
enum Format : u8 {
  FormatText = 1,   // UTF-8 plain text
  FormatHtml = 2,   // HTML
  FormatPng = 4,    // an image as an encoded PNG file
  FormatFiles = 8,  // file paths
  FormatAll = 15,
};

// What a drop does with the dragged data (bits): the source allows some, the target picks one.
enum DropEffect : u8 { DropNone = 0, DropCopy = 1, DropMove = 2, DropLink = 4 };

struct TransferData;

struct Event {
  EventKind kind = EventKind::KeyDown;
  u8 mods = 0;  // Mod bits
  Key key = Key::Unknown;
  bool repeat = false;
  MouseButton button = MouseButton::None;
  u8 clicks = 0;         // 1 single, 2 double, 3 triple... (MouseDown)
  bool precise = false;  // Wheel from a touchpad or high resolution wheel
  u32 codepoint = 0;
  V2 pos;    // logical pixels, relative to the client area
  V2 wheel;  // notches; +y = wheel rotated away from the user (scroll up), +x = right
  u64 time = 0;  // time_ns() when the event was processed
  // Text: the code point as UTF-8. CompositionUpdate: the preedit. CompositionEnd: the committed
  // text (empty: cancelled), the text the Text events after it carry. Valid during on_event only.
  Str text;
  u32 caret = 0;                     // CompositionUpdate: the caret, a byte offset into text
  Slice<const ImeSegment> segments;  // CompositionUpdate: clause styles in order (may be empty)
  u8 formats = 0;  // DragEnter, DragOver, Drop: Format bits the drag offers
  u8 effects = 0;  // DragEnter, DragOver, Drop: DropEffect bits the source allows
  const TransferData* data = nullptr;  // Drop: the dropped data, valid during on_event only
  PointerInfo pointer;  // MouseMove, MouseDown, MouseUp, MouseCancel, MouseLeave: which pointer
};

enum class Cursor : u8 { Arrow, IBeam, Hand, Crosshair, ResizeH, ResizeV, ResizeNWSE, ResizeNESW, Move, NotAllowed, Wait, Hidden, Count };

struct Window;

struct App {
  virtual void on_event(Window* w, const Event& e) = 0;
  // Called when a frame was requested or the window must be repainted (resize, DPI change).
  virtual void on_frame(Window* w) = 0;
  // True if a timed wake was handled without a frame. False: dispatch the normal frame.
  virtual bool handle_wake(Window*) { return false; }

 protected:
  ~App() = default;
};

// Who draws the window's title bar (WindowDesc::title_bar).
enum class TitleBar : u8 {
  System,  // the system (the default)
  // The app: the client area covers the whole window and the app draws its title bar at the top
  // (with its own content: tabs, a search field, menus) and the window buttons, in its theme's
  // colors; the window keeps the system's behavior (see "A title bar drawn by the app" below).
  Custom,
  // Custom where an app's title bar looks native (Windows, macOS), System elsewhere (Linux: window
  // managers decorate windows each their own way, and an undecorated X11 window has no shadow).
  Auto,
};

struct WindowDesc {
  Str title = "inkwell";
  i32 width = 1280;  // logical pixels (client area)
  i32 height = 800;
  i32 min_width = 0;
  i32 min_height = 0;
  // Shown where the OS can show the window before its first frame (X11 maps it first): the app's
  // background color avoids a flash of white or black. window_set_chrome's caption replaces it.
  Color background = rgb(0x000000);
  // Where the window was last time (window_placement): its normal frame, and whether it was
  // maximized. Windows only (elsewhere the window manager places windows and both are ignored); a
  // frame on no monitor anymore falls back to the system's place, and a launcher's show state
  // (STARTUPINFO: minimized, maximized) wins over `maximized`. Empty: the system's place.
  RectI placement = {};
  bool maximized = false;
  TitleBar title_bar = TitleBar::System;
};

bool init();
Window* window_create(const WindowDesc& desc, App* app);
// Safe inside event handlers: the window disappears immediately, its memory is freed by run().
void window_destroy(Window* w);

struct ShowTiming {
  u64 shown = 0;      // time_ns when the first frame was on the window and the window uncloaked
  u64 activated = 0;  // time_ns when activation returned (0: window_show did not activate)
};
// Shows the window with its first frame already rendered (no blank flash), then activates it.
// Activation comes after the first frame because its first time costs tens of milliseconds
// (input method setup). Follows the launcher's show state (STARTUPINFO): minimized starts get no
// frame until restored, maximized starts show maximized (window_create made them so), "show
// without activating" starts are not activated.
void window_show(Window* w, ShowTiming* timing = nullptr);
void window_request_frame(Window* w);
// Requests a frame no earlier than t (time_ns clock). The earliest pending request wins.
void window_request_frame_at(Window* w, u64 t);
// A timed wake that may do maintenance instead of drawing. A due content request wins.
void window_request_wake_at(Window* w, u64 t);
// Whether the window shows on screen: not minimized and, while occlusion is tracked
// (window_track_occlusion), not fully covered by other windows, on another virtual desktop, on
// displays that are off or behind the lock screen. Changes arrive as EventKind::Visibility. Frames
// still run when requested: an app stops its animation frames while the window does not show.
bool window_visible(Window* w);
// Follows full occlusion while on; off, a covered window counts as visible. Windows: flip model
// swap chains get no occlusion status for covered windows, so the platform layer checks the
// top-level windows above (the visible opaque ones covering the client area), when system-wide
// window event hooks report a foreground change, a move or resize that ended, a window minimized,
// restored, shown, hidden or cloaked anywhere, when the displays turn off or on, and once a
// second. The hooks wake the app on those events: apps track only while they animate. macOS (the
// window's occlusion state) and X11 (VisibilityNotify; a compositing window manager reports
// covered windows as unobscured) follow it always, at no cost.
void window_track_occlusion(Window* w, bool on);
V2i window_size_px(Window* w);
// The window's normal (restored) frame and whether it is maximized, for WindowDesc::placement and
// WindowDesc::maximized at the next start. Windows: the outer frame in workspace px
// (GetWindowPlacement). False where windows are placed by the window manager (X11, macOS).
bool window_placement(Window* w, RectI* frame, bool* maximized);
f32 window_scale(Window* w);
void window_set_cursor(Window* w, Cursor c);
void window_set_title(Window* w, Str title);
void* window_native(Window* w);  // HWND on Windows
// Accessibility: assistive technologies (screen readers, UI Automation clients) ask a window for
// its accessibility object when they first look at it; the handler answers from the app's
// accessibility tree (ui/a11y.h; ui/a11y_win32.cpp builds the providers). Nothing is built before
// the first request.
//   Windows: every WM_GETOBJECT reaches the handler with its wParam and lParam; it returns true with
//     the reply in *result (UiaReturnRawElementProvider's), or false for the system's default.
//   macOS and Linux: not yet (NSAccessibility and AT-SPI are parked): the handler is never called.
// A null handler removes it.
void window_set_access_handler(Window* w, Fn<bool(usize wparam, isize lparam, isize* result)> handler);
// Runs until quit() is called or every window is destroyed, then calls shutdown(). Returns the
// exit code.
i32 run();
// Dispatches pending OS messages and posted tasks without sleeping or running requested frames,
// for benchmarks that drive frames themselves. Returns false once quit() was called or the OS
// asked to quit.
bool pump();
void quit(i32 code = 0);
// Prepares for exit: X11 hands the clipboard to the clipboard manager (SAVE_TARGETS) so what the
// app copied stays pasteable after it exits. run() calls it before returning; apps that drive the
// loop with pump() call it before exiting. Safe to call more than once; the app may keep running.
void shutdown();
// Runs task on the main thread from run() or pump(), in posting order. Safe from any thread (a
// worker hands its result to the UI this way).
void post(Fn<void()> task);
// Holds posted tasks back while one lives (main thread): every frame holds one, so a nested loop
// run inside it (a window message answered while a render thread waits, a modal menu) does not run
// a task that replaces or destroys what the frame holds (a GPU taking over). They run once the
// last hold goes.
struct PostedHold {
  PostedHold();
  ~PostedHold();
  PostedHold(const PostedHold&) = delete;
  PostedHold& operator=(const PostedHold&) = delete;
};
// Process creation time on the time_ns clock (includes loader time before main).
u64 process_start_time_ns();

struct MemoryUsage {
  u64 private_bytes = 0;        // committed memory no other process shares
  u64 private_working_set = 0;  // resident private memory: what Task Manager shows as "Memory"
  u64 working_set = 0;          // resident memory, shared pages (DLLs, driver mappings) included
  u64 peak_working_set = 0;
};
MemoryUsage memory_usage();

// ---------------------------------------------------------------------------------------------
// System appearance and window chrome
//
//   platform::SystemTheme t = platform::system_theme();  // before the first frame
//   platform::window_set_chrome(win, {.dark = t.dark, .caption = bg, .text = fg, .border = line});
//   platform::window_show(win);
//   // EventKind::SystemTheme: system_theme() again, restyle, window_set_chrome with the new colors
//
// ui::AppWindow does this for UIs (ui::Runtime's theme mode): the theme follows the system or the
// app's choice, and the chrome takes the theme's resolved colors.

// What the user chose for the look of apps. Kept up to date by the OS's change notifications, no
// polling; each change sends EventKind::SystemTheme to every shown window.
//   Windows: the registry (Personalize AppsUseLightTheme and SystemUsesLightTheme, the DWM
//     AccentColor), SPI_GETHIGHCONTRAST and SPI_GETCLIENTAREAANIMATION (about 0.1 ms), read again
//     on WM_SETTINGCHANGE ("ImmersiveColorSet", SPI_SETHIGHCONTRAST...), WM_SYSCOLORCHANGE and
//     WM_DWMCOLORIZATIONCOLORCHANGED.
//   macOS: NSApp.effectiveAppearance (observed), NSColor.controlAccentColor
//     (NSSystemColorsDidChangeNotification), NSWorkspace's increase contrast and reduce motion
//     (NSWorkspaceAccessibilityDisplayOptionsDidChangeNotification).
//   Linux: the xdg-desktop-portal Settings (org.freedesktop.appearance color-scheme, accent-color,
//     contrast, reduced-motion; GNOME's org.gnome.desktop.interface enable-animations) and its
//     SettingChanged signal. For light/dark, a portal preference wins over GTK_THEME, then the
//     current screen's live XSettings, then the startup files (GTK settings.ini and KDE kdeglobals).
//     XSettings property and owner changes need no polling. platform::init queries the portal on a worker
//     (dlopen libdbus, a private session bus connection, Settings.ReadAll: about 3 ms with the
//     portal running), so the answer is usually there before the first frame; system_theme()
//     waits for it until 5 ms after init started at most. A portal slower than that (a loaded
//     machine; a D-Bus that starts on demand: 40 to 60 ms) answers later, as an
//     EventKind::SystemTheme: the app shows the files' theme until then.
struct SystemTheme {
  bool dark = false;        // apps should look dark
  bool shell_dark = false;  // Windows: the taskbar and Start menu are dark (SystemUsesLightTheme); elsewhere = dark
  // Windows: a high contrast theme; macOS: increase contrast; Linux: the portal's contrast.
  bool high_contrast = false;
  // prefers-reduced-motion. Windows: animation effects off; macOS: reduce motion; Linux: the
  // portal's reduced-motion, GNOME's animations off, GTK's gtk-enable-animations=0 or KDE's
  // AnimationDurationFactor=0.
  bool reduced_motion = false;
  Color accent;  // the user's accent color; alpha 0: none set, or unknown
  bool operator==(const SystemTheme&) const = default;
};
// The current appearance, cached once read: the change notifications keep it current. Windows
// sends them to windows only, so while no window exists every call reads it (about 0.1 ms), and so
// does the first call once one does.
SystemTheme system_theme();

// A window's frame (title bar, its text, the border) in the app's theme colors.
//   Windows 11: all of them (DWMWA_CAPTION_COLOR, DWMWA_TEXT_COLOR, DWMWA_BORDER_COLOR), dark for
//     the caption buttons (DWMWA_USE_IMMERSIVE_DARK_MODE). Windows 10: dark only (its frame
//     repaints at once).
//   macOS: dark picks the window's appearance (DarkAqua or Aqua: title text, buttons, border); the
//     caption becomes the title bar's color (a transparent title bar over the window's background
//     color). Text and border follow the appearance.
//   X11: dark sets _GTK_THEME_VARIANT, which window managers such as mutter follow for their
//     decorations; the caption becomes the window's background (what shows before the first
//     frame and while the window grows).
// A window starts with the system's frame; the first window_set_chrome replaces it.
struct WindowChrome {
  bool dark = false;
  Color caption;  // title bar background; alpha 0: the system's
  Color text;     // title text; alpha 0: the system's
  Color border;   // window border; alpha 0: the system's
  bool operator==(const WindowChrome&) const = default;
};
// Applies c, live: only what changed goes to the OS. Call it before window_show for the first
// chrome, so the window never appears with another one.
void window_set_chrome(Window* w, const WindowChrome& c);

// ---------------------------------------------------------------------------------------------
// A title bar drawn by the app (WindowDesc::title_bar = TitleBar::Custom).
//
//   platform::Window* w = platform::window_create({.title = "Files", .title_bar = TitleBar::Custom}, app);
//   // After each layout of the app's bar (40 px tall, a tab strip, the three window buttons):
//   HitRegion r[] = {{{0, 0, width, 40}, HitArea::Caption},          // the bar moves the window
//                    {{8, 4, 420, 40}, HitArea::Client},             // the tabs stay the app's
//                    {{width - 138, 0, width - 92, 40}, HitArea::Minimize},
//                    {{width - 92, 0, width - 46, 40}, HitArea::Maximize},
//                    {{width - 46, 0, width, 40}, HitArea::Close}};
//   platform::window_set_hit_regions(w, {r, 5});
//   // EventKind::WindowState: window_frame(w) says maximized (the restore icon), inactive (dim)...
//   // The buttons' clicks: window_minimize(w), window_maximize(w) or window_restore(w),
//   // window_request_close(w).
//
// ui::AppWindow does all of this for UIs: ui/components/titlebar.h draws the bar and its buttons,
// and the UI publishes the regions from its layout (ui/window.h).
//
// The window keeps the system's behavior: the caption moves it (with snapping; dragging a
// maximized window restores it), a double click on the caption maximizes or restores it, the edges
// and corners resize it, it keeps its shadow, and the window buttons are the system's to the
// system. Regions are copied and answer the system's questions directly (never a callback into the
// app while the OS waits), in paint order: the last region holding a point decides, points in none
// are Client (hit_area_at). Per system:
//   Windows: the frame keeps its resize borders and shadow on the sides and the bottom, the client
//     area covers the title bar (WM_NCCALCSIZE); while maximized it starts at the monitor's edge
//     (the frame hangs off the monitor), and leaves a 2 px edge to an auto-hide taskbar.
//     WM_NCHITTEST answers from the regions (HTCAPTION, HTMINBUTTON, HTMAXBUTTON, HTCLOSE,
//     HTSYSMENU), so dragging, double clicks, Aero Snap, the system menu (a right click on the
//     caption, Alt+Space) and on Windows 11 the snap layouts flyout over the maximize button are the
//     system's; a band along the top edge (the frame's resize border, inside the client area)
//     resizes while the window is not maximized. The pointer over the app's window buttons arrives
//     as the usual mouse events (they hover and press like any element, and their clicks call the
//     functions below); the system draws nothing there. Activation changes repaint no caption.
//     Windows 10 lost its frame's top border with the title bar: the app draws it
//     (WindowFrame::top_border).
//   macOS: a full size content view under a transparent title bar without the title; the traffic
//     lights stay (the system's), centered in the app's bar (the height of the Caption region at the
//     top), and WindowFrame::system_buttons says where they are. A press on a Caption region drags
//     the window (performWindowDragWithEvent), a double click does what the user chose in the Dock
//     settings (fill, zoom, minimize or do nothing). Fill uses the screen's visible frame;
//     it does not apply the system's window tiling margins.
//   X11: Auto keeps the system frame. Explicit Custom requests no WM decorations via
//     _MOTIF_WM_HINTS, and may lose the WM shadow. Without a live EWMH WM advertising
//     _NET_WM_MOVERESIZE it resolves to System. A press on a Caption region moves the
//     window once the pointer moved past the drag threshold (_NET_WM_MOVERESIZE), a double click
//     maximizes or restores it (_NET_WM_STATE), a right click shows the window manager's window menu
//     where it has one (_GTK_SHOW_WINDOW_MENU); a band along the edges (inside the window) resizes
//     it, with the resize cursors. Presses there never reach the app.
// window_set_hit_regions is ignored for windows with the system's title bar (it keeps the regions
// for a switch to the app's, window_set_title_bar).

// What a region of a custom title bar is to the system.
enum class HitArea : u8 {
  Client,      // the app's (interactive content in the bar: tabs, fields, menus)
  Caption,     // moves the window; a double click maximizes or restores it
  Minimize,    // the window buttons, drawn by the app
  Maximize,    // maximize or restore (Windows 11: the snap layouts flyout on hover)
  Close,
  SystemMenu,  // the window icon (Windows): a click shows the system menu, a double click closes
};

struct HitRegion {
  Rect rect;  // logical px, client area
  HitArea area = HitArea::Client;
  bool operator==(const HitRegion&) const = default;
};

// The regions of the app's title bar, in paint order (copied). Call after each layout that moved
// them; equal lists cost nothing.
void window_set_hit_regions(Window* w, Slice<const HitRegion> regions);

// What regions say about p (logical px, client area): the last region holding it, Client when none
// does. The backends answer the system with it.
inline HitArea hit_area_at(Slice<const HitRegion> regions, V2 p) {
  for (usize i = regions.len; i-- > 0;)
    if (regions[i].rect.contains(p)) return regions[i].area;
  return HitArea::Client;
}

// The window's state, for an app's title bar. EventKind::WindowState tells when it changes.
enum class CaptionButtons : u8 { Windows11, Windows10 };
struct WindowFrame {
  TitleBar title_bar = TitleBar::System;  // what the window has (Auto resolved): System or Custom
  bool active = false;      // the user's window (foreground, key): an inactive title bar dims
  bool maximized = false;   // the maximize button shows restore (macOS: zoomed)
  bool minimized = false;
  bool fullscreen = false;  // the whole monitor, no frame: no window buttons
  // A custom title bar's system buttons (macOS's traffic lights), logical px, client area: the
  // app's bar leaves them room. Empty where the app draws the buttons, and in fullscreen.
  Rect system_buttons;
  // Windows 10, custom title bar: the frame's top border went with the title bar, so the app draws a
  // line this thick (logical px: one device pixel) along the top of its bar, in top_border_color
  // when that is set (the accent, when the user shows it on title bars and borders) or else its own
  // border color. 0 elsewhere, and while maximized or fullscreen.
  f32 top_border = 0;
  Color top_border_color;
  // Whose window buttons an app's title bar draws (ui/components/titlebar.h replicates them: glyphs,
  // sizes, colors): Windows 10's or 11's on Windows; elsewhere Windows 11's shapes (X11 has no
  // standard look; macOS keeps its traffic lights).
  CaptionButtons caption_buttons = CaptionButtons::Windows11;
  // A high contrast theme (Windows): the system colors the window buttons take instead of the bar's,
  // as the system's own do: the caption's background and glyph (COLOR_ACTIVECAPTION and
  // COLOR_CAPTIONTEXT, the inactive pair while inactive) and the hovered or pressed button's
  // (COLOR_HIGHLIGHT, COLOR_HIGHLIGHTTEXT). Alpha 0 without one.
  Color contrast_caption, contrast_caption_text, contrast_highlight, contrast_highlight_text;
  bool operator==(const WindowFrame&) const = default;
};
WindowFrame window_frame(Window* w);

// What the window buttons do (with either title bar). The window changes once the caller returns
// (Windows posts a WM_SYSCOMMAND, macOS a task, X11 asks the window manager), so an event handler
// never sees the window resize under it; Resize and WindowState events follow.
// X11 reports maximized only once the WM sets both maximize axes, including changes made
// outside the app. A WM that ignores the request leaves the reported state unchanged.
void window_minimize(Window* w);
void window_maximize(Window* w);  // a maximized window stays so
void window_restore(Window* w);   // a maximized or minimized window goes back to its normal size
// The whole monitor without a frame (on), or back to the frame and the size it had (off).
// On macOS later requests wait for completion or failure. After 2 s without an acknowledgement
// or an observed change of the fullscreen bit, the toggle is treated as ignored. Only a newer
// request may then send another toggle.
void window_set_fullscreen(Window* w, bool on);
// What the system's close button does: EventKind::Close follows (the app decides).
void window_request_close(Window* w);
// The system menu (restore, move, size, minimize, maximize, close) at p (logical px, client area),
// for an app's title bar that opens it itself (a click on its window icon). X11: the window
// manager's window menu where it has one (_GTK_SHOW_WINDOW_MENU); macOS has none.
void window_show_system_menu(Window* w, V2 p);
// Who draws the title bar from now on (an app's setting), live: the window keeps its place and
// outer size, so the client area grows by the system's title bar or shrinks by it. Like the window
// buttons, the change happens once the caller returns (an event handler never sees the window
// resize under it); Resize and WindowState events follow. Auto resolves as in WindowDesc.
// On X11 a live return to the WM frame keeps the app caption until fresh frame extents
// show a system caption; removing the decoration hint is not confirmation from the WM.
void window_set_title_bar(Window* w, TitleBar t);

// ---------------------------------------------------------------------------------------------
// Clipboard and drag and drop data
//
//   TransferData d = {.text = "plain", .html = "<b>rich</b>"};
//   platform::clipboard_write(d);                     // copy: both formats at once
//   ArenaScope scope(scratch());
//   TransferData in;
//   if (platform::clipboard_read(scratch(), &in, FormatHtml | FormatText)) paste(in.html, in.text);

// App-defined data by MIME type ("application/x-inkwell-slice"), for apps that know the type.
// Windows registers the name as a clipboard format, X11 as an atom, macOS maps it to its dynamic
// UTI (reverse-DNS names are taken as UTIs).
struct CustomData {
  Str type;
  Slice<const u8> bytes;
};

// Data moved by the clipboard or drag and drop: any subset of the formats (empty means absent).
// Text is UTF-8 with \n line breaks (Windows CRLF is converted both ways, other line breaks are
// normalized to \n when reading).
struct TransferData {
  Str text;
  // Writing: an HTML fragment ("<b>bold</b> text"). Reading: the fragment on Windows (CF_HTML
  // between StartFragment and EndFragment), what the source wrote elsewhere (often a document
  // with a <meta charset>; macOS converts RTF and web archives when no HTML is offered).
  Str html;
  Slice<const u8> png;     // an encoded PNG file (reading converts Windows DIB and macOS TIFF images)
  Slice<const Str> files;  // absolute paths
  // What the files are for: DropCopy (copied: pasting copies them), DropMove (cut: pasting moves
  // them, then clipboard_cut_pasted), DropLink (Windows: pasting makes shortcuts). The file
  // managers' conventions, both ways: Windows "Preferred DropEffect" (Explorer), X11
  // x-special/gnome-copied-files (Nautilus, Nemo, Caja, Thunar) and application/x-kde-cutselection
  // (Dolphin). macOS has none: a cut is marked for inkwell apps only, Finder pastes it as a copy
  // (and offers no cut of its own: its files read as copies).
  DropEffect files_effect = DropCopy;
  Slice<const CustomData> custom;
  // Writing: keep the data out of clipboard history, cloud clipboard and clipboard managers
  // (passwords). Windows: ExcludeClipboardContentFromMonitorProcessing and friends; macOS:
  // org.nspasteboard.ConcealedType; X11: x-kde-passwordManagerHint.
  bool sensitive = false;

  // Format bits of the non-empty fields.
  u8 formats() const {
    return (u8)((text.len() ? FormatText : 0) | (html.len() ? FormatHtml : 0) | (png.len ? FormatPng : 0) |
                (files.len ? FormatFiles : 0));
  }
};

// The clipboard, or on X11 the PRIMARY selection: the last selected text, pasted with the middle
// button (set it when a selection is made, not on every change while dragging). Primary does not
// exist elsewhere: reading it finds nothing, writing it does nothing and returns false.
enum class Selection : u8 { Clipboard, Primary };

// Replaces the clipboard contents with every non-empty format of d, at once (a rich text copy
// puts HTML and plain text). X11: the app owns the selection and serves it (INCR for large data)
// until another app takes it. Returns false when the clipboard could not be written.
bool clipboard_write(const TransferData& d, Selection s = Selection::Clipboard);
// Reads the formats asked for (Format bits, plus custom types by name) into out, allocated from
// a. Formats the clipboard lacks stay empty. Returns false when none of them could be read.
// Synchronous everywhere: X11 asks the selection owner and waits for its answer, handling only
// selection traffic meanwhile (other events stay queued for the loop) and giving up after 1 s
// without progress, so a hung owner cannot freeze the app. Once an owner has let a request time
// out, reads from it fail at once until it answers after all or another app takes the clipboard.
// Reading the app's own selection takes no round trip.
bool clipboard_read(Arena& a, TransferData* out, u8 formats = FormatAll, Slice<const Str> custom = {},
                    Selection s = Selection::Clipboard);
// Format bits available now, without reading the data (enabling Paste). X11: asks the owner for
// its TARGETS (one round trip, same bounded wait).
u8 clipboard_formats(Selection s = Selection::Clipboard);
// True when the clipboard offers the custom type.
bool clipboard_has(Str type, Selection s = Selection::Clipboard);
// A number that changes whenever the clipboard changes, in any app: compare with an earlier
// value. Windows: the clipboard sequence number; macOS: the pasteboard change count; X11: XFixes
// selection notifications when the server has them, else only the app's own writes and losses.
u64 clipboard_change_count();
// After pasting files that were cut (files_effect DropMove) and moving them: tells the app that
// cut them (Explorer stops showing them cut: CFSTR_PASTESUCCEEDED) and empties the clipboard if
// it has not changed since change_count (clipboard_change_count() before the paste read it): its
// paths are gone. X11 without XFixes cannot tell other apps' changes and empties it regardless.
void clipboard_cut_pasted(u64 change_count);

// ---------------------------------------------------------------------------------------------
// Input methods (composition events: EventKind::CompositionStart, CompositionUpdate,
// CompositionEnd). Windows: IMM32 (TSF input methods reach it through the system's IMM bridge);
// macOS: NSTextInputClient; X11: XIM, on-the-spot preedit when the input method supports it, else
// over-the-spot at the caret (the input method draws the preedit), dead keys and compose
// sequences through the input method's filter.

// Where the caret is (logical px, client area; its height is the line's): input methods place
// their candidate list next to it. Call when the caret moves while a text input has focus.
// Windows keeps it until a composition needs it (IMM placement goes through TSF, a millisecond and
// more): the hidden system caret follows after the frame, the candidate list when a composition
// starts and while it goes on.
void window_set_ime_rect(Window* w, Rect caret);
// Input methods compose in text inputs only: turn them off while a non-text element has focus (a
// key on a button is a shortcut, not the start of a composition). On by default. Turning them off
// commits a composition in progress. Windows applies the change once the app is idle (switching
// costs milliseconds: TSF tells every text service; an animation in progress does not pay for it),
// half a second later at the latest, or before a key is read if one waits: changes in between
// coalesce. A refused switch retries before the next key read; if IMM keeps refusing, keys still
// work in the last confirmed state. On first show (including minimized or non-activating), a pending disable takes
// effect before activation so Windows need not load text services for an unused context.
void window_set_ime_enabled(Window* w, bool enabled);
// Ends a composition in progress (the user clicked elsewhere): commit delivers its text as Text
// events, otherwise it is dropped. After cancellation Windows ignores queued preedit and result
// strings until a new explicit start or an IME-handled key followed by a fresh preedit. A result
// accompanying that fresh preedit commits its clause; a result alone cannot reopen the session.
// Either way CompositionEnd comes first, carrying the committed text (empty when dropped).
void window_ime_finish(Window* w, bool commit);

// ---------------------------------------------------------------------------------------------
// Drag and drop (a drop target)

// Makes w a drop target: DragEnter, DragOver, DragLeave and Drop events follow. custom: app
// formats (MIME types) to read from drops besides the standard ones (TransferData::custom).
// Handlers may destroy the window or turn drops off; the rest of that drag then sends no events.
// Windows: OLE starts (OleInitialize) once the window is shown, so startup does not pay for it.
void window_set_drop_target(Window* w, bool enabled, Slice<const Str> custom = {});
// The answer to DragEnter and DragOver at the event's position: DropNone (the default) refuses
// the drop. An effect the source does not allow becomes one it does (copy, else move, else link).
// During Drop: what the app did with the data (DropMove lets the source delete its copy), which
// stands even if the handler then closes the window. Dropped files the app moves are its to move:
// Windows sources hear of an optimized move (they never delete the originals, which the app may
// still be copying), elsewhere file managers leave moves of files to the target anyway.
void window_set_drop_effect(Window* w, DropEffect e);

// ---------------------------------------------------------------------------------------------
// Drag and drop (a drag source)
//
//   void on_event(Window* w, const Event& e) override {
//     if (e.kind == EventKind::MouseMove && pressed && dist(e.pos, press_pos) > 4) {
//       pressed = false;  // the drag takes the button: no MouseUp follows
//       platform::drag_start(w, {.data = {.files = selected_paths()}, .effects = DropCopy | DropMove | DropLink},
//                            [](const DragResult& r) { if (r.effect == DropMove) refresh(); });
//     }
//   }

// An image that follows the pointer while dragging: RGBA8 with straight alpha, rows of stride
// bytes, in physical pixels; offset: where the pointer grabs it (physical pixels from its top left).
struct DragImage {
  const u8* rgba = nullptr;
  u32 width = 0, height = 0;
  usize stride = 0;
  V2i offset;
};

struct DragDesc {
  TransferData data;      // what is dragged (copied: it may go away once drag_start returns)
  u8 effects = DropCopy;  // DropEffect bits the target may choose from (files: usually all three)
  DragImage image;        // none: only the pointer shows the drag (X11 always)
};

struct DragResult {
  DropEffect effect = DropNone;  // what the target did; DropNone: refused or cancelled (Escape)
  // DropMove only: the target took a copy and leaves deleting the original to the app (Windows
  // targets doing an unoptimized move; other data than files elsewhere). False when the target
  // moved the files itself, as file managers do: they are gone from the source already.
  bool delete_source = false;
};

// Starts dragging d out of w: call while a mouse button is down over w (from a MouseDown or
// MouseMove handler, or a task posted from one while the button is still down). The drag takes that button: no MouseUp follows for it, the drop or a cancel
// ends the gesture. done runs on the main thread once the drag ends (never inside this call).
// Returns false when no drag could start (done is not called then). Drops on the app's own
// windows reach their drop targets as from any other app.
// Windows: OLE DoDragDrop with the shell's drag image, a modal loop during which frames and posted
// tasks keep running; X11: the XDND protocol (version 5) as the source; macOS: an
// NSDraggingSession.
bool drag_start(Window* w, const DragDesc& d, Fn<void(const DragResult&)> done);

// ---------------------------------------------------------------------------------------------
// File dialogs
//
//   FileFilter md[] = {{"Markdown", "*.md;*.markdown"}, {"All files", "*.*"}};
//   platform::file_dialog({.kind = FileDialogKind::Open, .parent = win, .filters = {md, 2}},
//                         [](const FileDialogResult& r) { if (r.paths.len) open(r.paths[0]); });

enum class FileDialogKind : u8 { Open, Save, Folder };

// An entry of the dialog's file type list: patterns separated by ';' ("*.md;*.markdown").
struct FileFilter {
  Str name;
  Str patterns;
};

struct FileDialogDesc {
  FileDialogKind kind = FileDialogKind::Open;
  Window* parent = nullptr;  // the dialog is modal to it (a sheet on macOS)
  Str title;                 // empty: the system's ("Open", "Save As")
  Str folder;                // initial folder; empty: the system's choice (often the last used)
  Str name;                  // Save: the suggested file name
  Slice<const FileFilter> filters;  // Open and Save; the first one is selected
  bool multiple = false;     // Open: allow choosing several files
};

struct FileDialogResult {
  Slice<const Str> paths;  // absolute paths of the chosen files or folder; empty: cancelled
  i32 filter = -1;         // index of the filter selected when the dialog closed (-1: unknown)
  Str error;               // why no dialog could be shown (Linux without a portal, zenity or kdialog)
};

// Shows a file dialog without blocking: done runs on the main thread when it closes (never
// inside this call), and the result is valid during that call. The app keeps running meanwhile
// (frames, timers, posted tasks); the parent window ignores input. Save always asks before
// replacing an existing file.
// Windows: IFileOpenDialog / IFileSaveDialog, run on a thread of their own so their modal loop
// never stalls the app's. macOS: NSOpenPanel / NSSavePanel (a sheet on the parent). Linux: the
// xdg-desktop-portal FileChooser over D-Bus (libdbus-1 loaded at run time), else zenity, else
// kdialog, else a result with an error.
void file_dialog(const FileDialogDesc& d, Fn<void(const FileDialogResult&)> done);

// ---------------------------------------------------------------------------------------------
// Shell

// Opens url with its default handler (browser, mail client...) without waiting for it. Returns
// false when no handler could be started.
bool open_url(Str url);
// Shows path selected in the system file manager, without waiting for it: Explorer, Finder, the
// FileManager1 D-Bus service (when the bus answers that none is there, the folder opens through
// xdg-open instead).
bool reveal_path(Str path);

enum class Folder : u8 {
  Home,
  Documents,
  Desktop,
  Downloads,
  Config,  // per-user app settings: %APPDATA%, ~/Library/Application Support, ~/.config
  Data,    // per-user app data: %LOCALAPPDATA%, ~/Library/Application Support, ~/.local/share
  Cache,   // %LOCALAPPDATA%, ~/Library/Caches, ~/.cache
  Temp,
};
// The folder's absolute path (native separators, none at the end), allocated from a; empty when
// unknown. Config, Data and Cache are the shared bases: apps add their own folder. Linux follows
// the XDG variables and user-dirs.dirs.
Str known_folder(Arena& a, Folder f);

}  // namespace iw::platform
