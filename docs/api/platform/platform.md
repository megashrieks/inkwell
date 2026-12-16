# `platform/platform.h`

Cross-platform OS event loop, input events, window descriptors, custom title bar hit testing, system appearance, asynchronous file dialogs, and shell utilities.

`platform/platform.h` (namespace `iw::platform`) abstracts native desktop backends across Windows, macOS, and Linux/X11. The event loop sleeps when idle (0% CPU when no frames are requested and no OS repaints occur), and heavy subsystems such as COM/OLE or X11 input methods initialize lazily on first use. Borrowed `Str` fields and `TransferData*` pointers delivered inside `Event` or `FileDialogResult` are valid only for the duration of their callback and must be copied if retained. Pointer events from mouse, touch, and pen share `EventKind::Mouse*` and carry device details in `PointerInfo` (with `PointerType` and `PenBits`, documented below).

Public signatures share `u8`, `u16`, `u32`, `u64`, `i32`, and `f32` (`base/core.h`), `Arena` (`base/memory.h`), `Slice` (`base/array.h`), `Str` (`base/str.h`), `Fn` (`base/fn.h`), and `V2`, `Rect`, `RectI`, `Color`, and `rgb` (`base/math.h`), plus lower-level `platform/platform.h` types `Window` (opaque native window handle), `ImeSegment` (preedit clause byte range and underline style), and `TransferData` (clipboard and drag-and-drop payload).

```cpp
enum class Key : u16 {
  Unknown, A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z, Num0,
  Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9, F1, F2, F3, F4, F5, F6, F7, F8, F9, F10,
  F11, F12, F13, F14, F15, F16, F17, F18, F19, F20, F21, F22, F23, F24, Escape, Enter, Tab,
  Backspace, Insert, Delete, Left, Right, Up, Down, PageUp, PageDown, Home, End, Space,
  CapsLock, ScrollLock, NumLock, PrintScreen, Pause, Menu, Shift, Control, Alt, Super, Minus,
  Equal, LeftBracket, RightBracket, Backslash, Semicolon, Apostrophe, Comma, Period, Slash,
  Grave, Kp0, Kp1, Kp2, Kp3, Kp4, Kp5, Kp6, Kp7, Kp8, Kp9, KpDecimal, KpDivide, KpMultiply,
  KpSubtract, KpAdd, KpEnter, Count
};
```

Physical/virtual keyboard key enum (`u16`) covering `Unknown`, letters `A..Z`, top-row digits `Num0..Num9`, function keys `F1..F24`, navigation and editing keys (`Escape`, `Enter`, `Tab`, `Backspace`, `Insert`, `Delete`, arrows, `PageUp`/`PageDown`, `Home`/`End`, `Space`), lock/system keys (`CapsLock`, `ScrollLock`, `NumLock`, `PrintScreen`, `Pause`, `Menu`), modifiers (`Shift`, `Control`, `Alt`, `Super`), US punctuation keys (`Minus` through `Grave`), numeric keypad keys (`Kp0..KpEnter`), and sentinel `Count`. Delivered in `Event::key` for `KeyDown` and `KeyUp`.

Example (`type_Key.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

constexpr auto example = Key::A;
```

Selects the `Key::A` enumerator as a `constexpr` value. Compare `event.key` against `Key` enumerators in `KeyDown` and `KeyUp` handlers for keyboard shortcuts and navigation, and use `EventKind::Text` for typed character input.

```cpp
enum Mod : u8 {
  ModShift = 1, ModCtrl = 2, ModAlt = 4, ModSuper = 8
};
```

Unscoped bitmask enum (`u8`) of active keyboard modifier keys carried in `Event::mods`: `ModShift = 1`, `ModCtrl = 2`, `ModAlt = 4`, and `ModSuper = 8` (Command on macOS, Super/Windows key elsewhere). Combine with bitwise OR when matching shortcuts and test with `(e.mods & ModCtrl) != 0`.

Example (`type_Mod.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

constexpr auto example = Mod::ModShift;
```

Selects the `Mod::ModShift` modifier bit as a `constexpr` constant. Test `event.mods` against `Mod` flags on key, pointer, wheel, and drag events rather than tracking modifier press state manually.

```cpp
enum class MouseButton : u8 {
  None, Left, Right, Middle, X1, X2
};
```

Mouse and pointer button enum (`u8`) stored in `Event::button` for `MouseDown` and `MouseUp`: `None` (used on hover `MouseMove`), `Left`, `Right` (also emitted when a pen barrel button is pressed), `Middle`, `X1`, and `X2`.

Example (`type_MouseButton.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

constexpr auto example = MouseButton::Left;
```

Selects the `MouseButton::Left` enumerator as a `constexpr` constant. Switch on `event.button` during `MouseDown` and `MouseUp` to distinguish primary clicks, context menus, pen barrel clicks (`MouseButton::Right`), and auxiliary mouse buttons.

```cpp
enum class EventKind : u8 {
  KeyDown, KeyUp, Text, MouseMove, MouseDown, MouseUp, MouseCancel, Wheel, MouseLeave, Resize, Scale, FocusIn, FocusOut, Close, Expose, CompositionStart, CompositionUpdate, CompositionEnd, DragEnter, DragOver, DragLeave, Drop, Visibility, SystemTheme, WindowState, EndSession
};
```

26-value `enum class EventKind : u8` discriminating every OS notification delivered to a window: keyboard (`KeyDown`, `KeyUp`, `Text`), pointer (`MouseMove`, `MouseDown`, `MouseUp`, `MouseCancel`, `Wheel`, `MouseLeave`), window geometry and focus (`Resize`, `Scale`, `FocusIn`, `FocusOut`, `Close`, `Expose`), IME composition (`CompositionStart`, `CompositionUpdate`, `CompositionEnd`), drag and drop (`DragEnter`, `DragOver`, `DragLeave`, `Drop`), and system/lifecycle transitions (`Visibility`, `SystemTheme`, `WindowState`, `EndSession`). `MouseCancel` signals capture loss or touch/pen takeover (end presses and revert drags without clicking); `EndSession` (currently Windows `WM_ENDSESSION`) warns that the OS may terminate the process immediately upon return so persistence must run synchronously inside the handler.

Example (`type_EventKind.inc`):

```cpp
#include "platform/platform.h"

using namespace iw::platform;

bool ends_pointer_gesture(EventKind kind) {
  return kind == EventKind::MouseUp || kind == EventKind::MouseCancel;
}
```

Helper `ends_pointer_gesture(EventKind kind)` that treats both `EventKind::MouseUp` and `EventKind::MouseCancel` as ending an active pointer press. Remember to distinguish the two when triggering clicks: `MouseCancel` cancels without firing click actions.

```cpp
struct Event {
  EventKind kind = EventKind::KeyDown;
  u8 mods = 0;
  Key key = Key::Unknown;
  bool repeat = false;
  MouseButton button = MouseButton::None;
  u8 clicks = 0;
  bool precise = false;
  u32 codepoint = 0;
  V2 pos;
  V2 wheel;
  u64 time = 0;
  Str text;
  u32 caret = 0;
  Slice<const ImeSegment> segments;
  u8 formats = 0;
  u8 effects = 0;
  const TransferData* data = nullptr;
  PointerInfo pointer;
};
```

Unified input and window notification struct populated according to `kind`: `mods` (`Mod` bits), `key` and `repeat` (`KeyDown`/`KeyUp`), `button` and `clicks` (`1` single, `2` double, `3` triple on `MouseDown`), `precise` (high-resolution/touchpad `Wheel`), `codepoint` (`Text`, one event per committed scalar value), `pos` (logical px relative to client area), `wheel` (notches, `+y` scroll up, `+x` right), `time` (`time_ns()` when processed), `text` (UTF-8 for `Text`, preedit for `CompositionUpdate`, committed text or empty when cancelled for `CompositionEnd`), `caret` (byte offset into `text`) and `segments` (`CompositionUpdate`), `formats`/`effects`/`data` (drag and drop), and `pointer` (`PointerInfo`). Borrowed `text`, `segments`, and `data` remain valid only until `on_event` returns.

Example (`type_Event.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

// In on_event, consume borrowed text and drop data before the callback returns.
usize preedit_bytes(const Event& event) {
  return event.kind == EventKind::CompositionUpdate ? event.text.len() : 0;
}

// CompositionEnd carries what the composition committed (empty: cancelled); the same code points
// follow as Text events.
bool composition_committed(const Event& event) {
  return event.kind == EventKind::CompositionEnd && event.text.len();
}
```

Demonstrates two safe `on_event` inspection helpers: `preedit_bytes` reads the borrowed `event.text.len()` on `EventKind::CompositionUpdate`, and `composition_committed` checks `EventKind::CompositionEnd` for non-empty committed text before matching `Text` events arrive.

```cpp
enum class TitleBar : u8 {
  System, Custom, Auto
};
```

Selects who draws the window title bar in `WindowDesc::title_bar` and `WindowFrame::title_bar`: `System` (OS-drawn standard frame, default), `Custom` (client area covers the entire window while the app draws its own title bar and registers `HitRegion`s, retaining native dragging, snapping, and resize borders), and `Auto` (resolves to `Custom` on Windows and macOS where custom title bars match native chrome, and `System` on Linux/X11 where window managers vary and undecorated windows can lose shadows). On X11, explicit `Custom` falls back to `System` if no EWMH window manager advertises `_NET_WM_MOVERESIZE`.

Example (`type_TitleBar.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

constexpr auto example = TitleBar::System;
```

Selects `TitleBar::System` as a `constexpr` constant. Pass `TitleBar::Auto` in `WindowDesc::title_bar` when your UI draws a custom title bar on Windows and macOS while deferring to window-manager decorations on Linux.

```cpp
struct WindowDesc {
  Str title = "inkwell";
  i32 width = 1280;
  i32 height = 800;
  i32 min_width = 0;
  i32 min_height = 0;
  Color background = rgb(0x000000);
  RectI placement = {};
  bool maximized = false;
  TitleBar title_bar = TitleBar::System;
};
```

Creation descriptor passed to `window_create`: `Str title = "inkwell"`, initial logical client size `width = 1280` and `height = 800`, optional minimum logical client size `min_width = 0` and `min_height = 0`, initial `Color background = rgb(0x000000)` (prevents bright flash before the first frame where the OS maps early), saved restored outer frame `RectI placement = {}` and `bool maximized = false` (Windows only; ignored on macOS/X11, falls back to OS placement if off-monitor, and launcher `STARTUPINFO` show state overrides `maximized`), and `TitleBar title_bar = TitleBar::System`.

Example (`type_WindowDesc.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

WindowDesc example() { return {.title = "Notes", .width = 720, .height = 480}; }
```

Constructs a `WindowDesc` titled `"Notes"` with a `720` by `480` logical-pixel client area while keeping defaults for minimum bounds (`0`), initial black background color, OS placement, non-maximized start, and `TitleBar::System`.

```cpp
bool init();
```

Initializes the platform backend and must be called once on the main thread before creating windows or running the loop. On Windows sets Per-Monitor-V2 DPI awareness, reads `STARTUPINFO`, and creates the loop wake event; on macOS initializes `NSApplication` with regular activation policy and delegate; on Linux/X11 configures `LC_CTYPE`, calls `XInitThreads`, starts the background portal theme query, and connects to the X display. Returns `false` if initialization fails (for example when no X11 display is available).

Example (`init.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

auto example() {
  return init();
}
```

Initializes the platform backend on the main thread via `init()` and returns `bool`. Abort startup cleanly if `init()` returns `false` before calling window creation, system theme queries, or event-loop functions.

```cpp
i32 run();
```

Runs the main platform event loop, sleeping at 0% CPU when idle and dispatching OS events, requested frames, timed wakes, and `post()` tasks until either `quit()` is called or every window has been destroyed. Calls `shutdown()` automatically before returning the exit code supplied to `quit()` (or `0` when exiting because all windows closed).

Example (`run.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

auto example() {
  return run();
}
```

Enters the platform event loop via `run()` and returns the integer exit code once `quit()` is invoked or the last window closes. Typical `main()` functions return `run()` directly after creating and showing windows.

```cpp
void quit(i32 code = 0);
```

Signals `run()` (and `pump()`) to terminate with exit status `code` (default `0`). On macOS also posts a wakeup so a sleeping loop exits promptly; call from the main thread (for example inside an event handler, or via `post([code] { quit(code); })` from worker threads).

Example (`quit.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

auto example() {
  return quit();
}
```

Requests clean termination of the platform event loop with default exit code `0` via `quit()`. Any currently running frame or handler unwinds cleanly before `run()` invokes `shutdown()` and returns `0`.

```cpp
void shutdown();
```

Performs exit-time platform cleanup: on Linux/X11 hands any owned clipboard selections to the clipboard manager (`SAVE_TARGETS`) so copied data stays pasteable after exit, tears down active drags, and shuts down XInput2; no-op on Windows and macOS where OS clipboard services persist automatically. Called automatically by `run()` before returning; apps driving the loop manually with `pump()` must call `shutdown()` before exiting. Safe to call more than once.

Example (`shutdown.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

auto example() {
  return shutdown();
}
```

Invokes `shutdown()` to flush platform exit state such as X11 clipboard handoff. Call this manually before exiting if your application drives events with `pump()` instead of `run()`.

```cpp
void post(Fn<void()> task);
```

Enqueues `task` (`Fn<void()>`) to run on the main thread in FIFO posting order from `run()` or `pump()`, waking the main event loop immediately. Safe to call from any worker thread to hand asynchronous results back to the UI. While a frame is executing, posted tasks are held back by `PostedHold` until the frame finishes so nested modal loops never run tasks mid-frame.

Example (`post.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

auto example(Fn<void()> task) {
  return post(task);
}
```

Queues a `Fn<void()>` callback `task` for main-thread execution via `post(task)`. Worker threads use `post` to deliver I/O results, file-dialog updates, or background computation results safely to UI state.

```cpp
struct SystemTheme {
  bool dark = false;
  bool shell_dark = false;
  bool high_contrast = false;
  bool reduced_motion = false;
  Color accent;
  bool operator==(const SystemTheme&) const = default;
};
```

User-selected OS appearance preferences returned by `system_theme()` and refreshed automatically via OS change notifications (delivering `EventKind::SystemTheme` to every shown window without polling): `bool dark` (apps should use dark theme), `bool shell_dark` (Windows taskbar/Start menu dark state from `SystemUsesLightTheme`; equals `dark` on macOS and Linux), `bool high_contrast` (Windows high-contrast theme, macOS Increase Contrast, or Linux portal contrast), `bool reduced_motion` (prefers reduced animations), and `Color accent` (alpha `0` when unset or unknown). Supports defaulted memberwise `operator==`.

```cpp
// SystemTheme member
bool operator==(const SystemTheme&) const = default;
```

Defaulted memberwise equality comparison across `dark`, `shell_dark`, `high_contrast`, `reduced_motion`, and `accent`. Returns `true` when two `SystemTheme` snapshots represent identical OS appearance preferences, allowing hosts to skip no-op theme rebuilds.

Example (`type_SystemTheme.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

decltype(auto) example(const SystemTheme& self, const SystemTheme& arg0) {
  return self.operator==(arg0);
}
```

Compares two `SystemTheme` snapshots via `self.operator==(arg0)` (written `a == b` in normal code). Comparing previous and new `system_theme()` snapshots lets hosts avoid redundant re-theming when an unrelated OS setting fires.

```cpp
SystemTheme system_theme();
```

Returns the current cached `SystemTheme` without polling; OS change notifications keep it current and emit `EventKind::SystemTheme` on changes. On Windows, while no window exists to receive messages, each call re-reads the registry and system parameters (~0.1 ms). On Linux/X11, `init()` queries `xdg-desktop-portal` asynchronously on a worker thread, and `system_theme()` waits at most 5 ms past `init()` before falling back to `GTK_THEME`, XSettings, and desktop config files (delivering `EventKind::SystemTheme` if the portal responds later).

Example (`system_theme.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

auto example() {
  return system_theme();
}
```

Reads the active OS appearance preferences (`dark`, `shell_dark`, `high_contrast`, `reduced_motion`, and `accent`) via `system_theme()`. Call once before rendering the first frame to select the initial theme, and again whenever `EventKind::SystemTheme` arrives.

```cpp
enum class HitArea : u8 {
  Client, Caption, Minimize, Maximize, Close, SystemMenu
};
```

Classification enum (`u8`) describing how the OS treats a `HitRegion` inside a `TitleBar::Custom` window: `Client` (interactive app content such as tabs, inputs, or menus), `Caption` (draggable title bar; double-click maximizes/restores), `Minimize`, `Maximize` (maximize/restore; on Windows 11 hovering opens the system snap-layouts flyout), `Close`, and `SystemMenu` (Windows window icon: single-click shows the system menu, double-click closes).

Example (`type_HitArea.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

constexpr auto example = HitArea::Client;
```

Selects `HitArea::Client` as a `constexpr` constant. Place `HitArea::Client` regions after a spanning `HitArea::Caption` region so interactive controls inside the title bar receive normal mouse input instead of starting window drags.

```cpp
struct HitRegion {
  Rect rect;
  HitArea area = HitArea::Client;
  bool operator==(const HitRegion&) const = default;
};
```

One logical-pixel client-area rectangle (`Rect rect`) paired with its `HitArea area = HitArea::Client` for a custom title bar. Regions are passed to `window_set_hit_regions` in paint order (copied by the backend): the **last** region containing a point wins, and points outside all regions default to `HitArea::Client`. Supports defaulted memberwise `operator==`.

```cpp
// HitRegion member
bool operator==(const HitRegion&) const = default;
```

Defaulted memberwise equality comparison checking both `rect` and `area`. Returns `true` when two `HitRegion` structs cover the same logical-pixel client rectangle with the same `HitArea` classification, enabling fast change checks on layout updates.

Example (`type_HitRegion.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

decltype(auto) example(const HitRegion& self, const HitRegion& arg0) {
  return self.operator==(arg0);
}
```

Compares two `HitRegion` entries for equality via `self.operator==(arg0)` (idiomatically `a == b`). Backends use region equality to skip redundant OS hit-region updates when layout has not moved title-bar elements.

```cpp
enum class CaptionButtons : u8 {
  Windows11, Windows10
};
```

Visual style enum (`u8`) identifying which native caption button glyph and metric set an app-drawn custom title bar should replicate (`Windows11` or `Windows10`). Reported in `WindowFrame::caption_buttons` (matches the OS version on Windows; defaults to `Windows11` on Linux/X11; macOS keeps native traffic-light buttons in `WindowFrame::system_buttons`).

Example (`type_CaptionButtons.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

constexpr auto example = CaptionButtons::Windows11;
```

Selects `CaptionButtons::Windows11` as a `constexpr` constant. Inspect `WindowFrame::caption_buttons` in custom title bar renderers (as `ui/components/titlebar.h` does) so drawn caption button glyphs, sizes, and hover colors match the host OS.

```cpp
struct WindowFrame {
  TitleBar title_bar = TitleBar::System;
  bool active = false;
  bool maximized = false;
  bool minimized = false;
  bool fullscreen = false;
  Rect system_buttons;
  f32 top_border = 0;
  Color top_border_color;
  CaptionButtons caption_buttons = CaptionButtons::Windows11;
  Color contrast_caption, contrast_caption_text, contrast_highlight, contrast_highlight_text;
  bool operator==(const WindowFrame&) const = default;
};
```

Snapshot of a window's frame and chrome state returned by `window_frame(w)` and updated whenever `EventKind::WindowState` arrives: resolved `TitleBar title_bar` (`System` or `Custom`, never `Auto`), `active`, `maximized` (zoomed on macOS), `minimized`, `fullscreen`, `Rect system_buttons` (logical-px bounds of macOS traffic lights to reserve space around; empty on Windows/X11 and in fullscreen), `f32 top_border` and `Color top_border_color` (1-device-pixel top frame border to draw on Windows 10 custom title bars when not maximized/fullscreen; `0` elsewhere), `CaptionButtons caption_buttons`, and Windows high-contrast button colors (`contrast_caption`, `contrast_caption_text`, `contrast_highlight`, `contrast_highlight_text`; alpha `0` outside high contrast). Supports defaulted `operator==`.

```cpp
// WindowFrame member
bool operator==(const WindowFrame&) const = default;
```

Defaulted memberwise equality comparison across every field of `WindowFrame`: `title_bar`, window state flags (`active`, `maximized`, `minimized`, `fullscreen`), `system_buttons`, `top_border`, `top_border_color`, `caption_buttons`, and all four high-contrast button colors.

Example (`type_WindowFrame.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

decltype(auto) example(const WindowFrame& self, const WindowFrame& arg0) {
  return self.operator==(arg0);
}
```

Compares two `WindowFrame` snapshots for equality via `self.operator==(arg0)` (idiomatically `a == b`). Comparing consecutive `window_frame(w)` snapshots lets hosts avoid rebuilding custom title bar state when `EventKind::WindowState` reports unchanged chrome metrics.

```cpp
enum class FileDialogKind : u8 {
  Open, Save, Folder
};
```

Operation mode enum (`u8`) for `FileDialogDesc::kind`: `Open` (choose one or, with `multiple = true`, several existing files), `Save` (choose a destination file path; always prompts before replacing an existing file), and `Folder` (choose an existing or newly created directory).

Example (`type_FileDialogKind.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

void example(Window* parent, Fn<void(const FileDialogResult&)> finish) {
  file_dialog({.kind = FileDialogKind::Open, .parent = parent}, finish);
}
```

Opens an asynchronous file picker modal to `parent` with `FileDialogKind::Open` via `file_dialog(...)`, delivering the selected paths (or empty slice on cancel) to `finish` on the main thread when the dialog closes.

```cpp
struct FileFilter {
  Str name;
  Str patterns;
};
```

One selectable file-type entry for `FileDialogDesc::filters`: human-readable label `Str name` (for example `"Markdown"`) and semicolon-separated glob `Str patterns` (for example `"*.md;*.markdown"`). Ignored when `kind == FileDialogKind::Folder`; on macOS `Save`, only the first filter's types apply.

Example (`type_FileFilter.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

auto example(const FileFilter& value) { return value.name; }
```

Reads the display label `value.name` from a `FileFilter` entry. Pair each `name` with semicolon-separated `patterns` such as `"*.md;*.markdown"` or `"*.*"` when building a filter slice for `FileDialogDesc`.

```cpp
struct FileDialogDesc {
  FileDialogKind kind = FileDialogKind::Open;
  Window* parent = nullptr;
  Str title;
  Str folder;
  Str name;
  Slice<const FileFilter> filters;
  bool multiple = false;
};
```

Configuration passed to `file_dialog`: `FileDialogKind kind = FileDialogKind::Open`, optional `Window* parent = nullptr` (modal parent; sheet on macOS), `Str title` (empty uses OS default such as `"Open"` or `"Save As"`), initial `Str folder` (empty uses OS default/last folder), suggested Save file `Str name`, `Slice<const FileFilter> filters` (first entry selected by default for `Open` and `Save`), and `bool multiple = false` (allows multi-file selection in `Open`). All strings and filter slices are copied before `file_dialog` returns.

Example (`type_FileDialogDesc.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

auto example(const FileDialogDesc& value) { return value.kind; }
```

Reads the dialog mode `value.kind` from a `FileDialogDesc`. Because `file_dialog` copies every `Str` and `FileFilter` out of the descriptor immediately, stack-allocated descriptors do not need to outlive the asynchronous dialog.

```cpp
struct FileDialogResult {
  Slice<const Str> paths;
  i32 filter = -1;
  Str error;
};
```

Outcome delivered to `file_dialog`'s `done` callback on the main thread: `Slice<const Str> paths` (absolute paths of chosen files or folder; empty if the user cancelled or an error occurred), `i32 filter = -1` (zero-based index of the active `FileFilter` on close, or `-1` if unavailable), and `Str error` (non-empty when no dialog backend could run, such as missing COM on Windows or missing portal/zenity/kdialog on Linux). All slices and strings are valid **only** during `done`; copy any paths you need to retain.

```cpp
void file_dialog(const FileDialogDesc& d, Fn<void(const FileDialogResult&)> done);
```

Displays a native file or folder dialog asynchronously without blocking the event loop: frames, timers, and `post()` tasks continue running while `d.parent` ignores input, and `done` always runs on the main thread after the dialog closes (never synchronously inside `file_dialog`). Windows runs `IFileOpenDialog`/`IFileSaveDialog` on a dedicated worker thread; macOS presents `NSOpenPanel`/`NSSavePanel` (as a sheet on `parent`); Linux tries `xdg-desktop-portal` `FileChooser` over D-Bus, then `zenity`, then `kdialog` (selectable via `IW_FILE_DIALOG`), reporting an error string if none is available.

Example: `type_FileDialogKind.inc`, above.

```cpp
bool open_url(Str url);
```

Opens `url` asynchronously using the system's default handler for its scheme (such as web browser or mail client) without waiting for the launched application. Requires a valid RFC 3986 scheme of at least two characters followed by `':'` (rejecting bare file paths and single-letter Windows drive paths like `C:\...`). Returns `false` if the scheme check fails or no handler could be started.

Example (`open_url.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

auto example(Str url) { return open_url(url); }
```

Launches the OS default handler for `url` via `open_url(url)` and returns `bool` indicating whether launch succeeded. Always pass a full scheme-prefixed URL such as `"https://..."` or `"mailto:..."`.

```cpp
bool reveal_path(Str path);
```

Opens the system file manager asynchronously with `path` selected (Windows shell file manager, macOS `NSWorkspace` file viewer, or Linux `org.freedesktop.FileManager1` D-Bus service with fallback to opening the parent folder if no FileManager1 service is registered). Returns `false` for empty `path` or if launching the file manager fails.

Example (`reveal_path.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

auto example(Str path) { return reveal_path(path); }
```

Reveals `path` highlighted in the user's native file manager via `reveal_path(path)` without blocking the event loop, returning `false` if `path` is empty or the shell request cannot be started.

```cpp
enum class Folder : u8 {
  Home, Documents, Desktop, Downloads, Config, Data, Cache, Temp
};
```

Standard per-user OS directory enum (`u8`) passed to `known_folder`: `Home`, `Documents`, `Desktop`, `Downloads`, `Config` (roaming settings base: `%APPDATA%`, `~/Library/Application Support`, `$XDG_CONFIG_HOME` or `~/.config`), `Data` (local app data base: `%LOCALAPPDATA%`, `~/Library/Application Support`, `$XDG_DATA_HOME` or `~/.local/share`), `Cache` (`%LOCALAPPDATA%`, `~/Library/Caches`, `$XDG_CACHE_HOME` or `~/.cache`), and `Temp` (`GetTempPathW`, `NSTemporaryDirectory`, `$TMPDIR` or `"/tmp"`).

```cpp
Str known_folder(Arena& a, Folder f);
```

Resolves standard directory `f` to an absolute path using native path separators with no trailing separator (preserving root paths such as `"/"` or `"C:\\"`), allocated from `Arena` `a`. Returns an empty `Str` if the directory cannot be determined (for example on Linux when `HOME` is unset). `Config`, `Data`, and `Cache` return shared per-user base directories; append your application's own folder name before creating files. On Linux, `Documents`, `Desktop`, and `Downloads` honor `user-dirs.dirs` before falling back to `$HOME/...`.

Example (`type_Folder.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

auto example(Arena& a) {
  return known_folder(a, Folder::Home);
}
```

Resolves the current user's home directory into `Arena` `a` via `known_folder(a, Folder::Home)`. Append an app-specific subdirectory when storing files under shared bases such as `Folder::Config`, `Folder::Data`, or `Folder::Cache`.

```cpp
enum class PointerType : u8 {
  Mouse, Touch, Pen
};
```

Device class enum (`u8`) carried in `PointerInfo::type` identifying what generated a `MouseMove`, `MouseDown`, `MouseUp`, `MouseCancel`, or `MouseLeave` event: `Mouse`, `Touch`, or `Pen`. Routing all three through the same `EventKind::Mouse*` events lets pointer-agnostic UI controls handle touch and stylus input automatically.

```cpp
enum PenBits : u8 {
  PenBarrel = 1, PenEraser = 2, PenInverted = 4
};
```

Unscoped bitmask enum (`u8`) stored in `PointerInfo::pen` reporting stylus button and orientation state: `PenBarrel = 1` (barrel side button held; pressing it reports `MouseButton::Right`), `PenEraser = 2` (eraser tip touching the surface), and `PenInverted = 4` (stylus held upside down while hovering or touching). Always `0` for `Mouse` and `Touch`.

```cpp
struct PointerInfo {
  u32 id = 0;
  PointerType type = PointerType::Mouse;
  u8 pen = 0;
  f32 pressure = 0;
  V2 tilt;
};
```

Per-pointer metadata attached to every `EventKind::Mouse*` event (`Event::pointer`): `u32 id = 0` (`0` for the mouse; nonzero stable identifier from `MouseDown` through `MouseUp`/`MouseCancel` for each concurrent touch contact or pen, reusable afterward), `PointerType type = PointerType::Mouse`, `u8 pen = 0` (`PenBits`), `f32 pressure = 0` (`0..1` for pen when touching, `0` when hovering or mouse, `0.5` for touch without hardware pressure data), and `V2 tilt` (pen tilt in degrees from vertical in `-90..90`, `+x` right, `+y` toward the user). Touch contacts emit no pre-contact hover `MouseMove`; pens emit hover `MouseMove` with `MouseButton::None` and `MouseLeave` when leaving range.

Example (`pen.inc`):

```cpp
#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

bool example(const Event& e) {
  return e.pointer.type == PointerType::Pen && (e.pointer.pen & PenEraser) != 0;
}
```

Tests whether a pointer `Event` originated from a stylus eraser touching the surface by checking `e.pointer.type == PointerType::Pen && (e.pointer.pen & PenEraser) != 0` on `Event::pointer`.
