// Win32 platform backend.
//
// Heavy subsystems start on first use: imm32, ole32 and shell32 are loaded at run time, OLE
// (drag and drop) initializes once a drop target window is shown, COM (file dialogs, shell) runs
// on the worker threads that need it. Startup pays for none of them.
#include "platform/platform.h"
#include "platform/ime_result_internal.h"
#include "platform/private_memory_fields.h"
#include "platform/platform_util.cpp"

#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <psapi.h>
#include <imm.h>
#include <ole2.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <stdlib.h>
#include <wtsapi32.h>  // types only: wtsapi32.dll is loaded at run time (tests)

#pragma comment(lib, "user32")
#pragma comment(lib, "gdi32")
#pragma comment(lib, "dwmapi")
#pragma comment(lib, "uuid")

namespace iw::platform {

struct DropTarget;

enum class NativeImeSession : u8 { Idle, Active, Cancelling, Cancelled, AwaitPreedit };

struct Window {
  HWND hwnd = nullptr;
  App* app = nullptr;
  Window* next = nullptr;
  V2i size_px;
  V2i min_size;  // logical pixels
  f32 scale = 1;
  util::FrameRequests requests;
  util::FrameCounts counts;
  bool shown = false;  // events and frames flow only after window_show (the app is ready then)
  bool start_maximized = false;  // created maximized: window_show shows it so (SW_SHOWNA)
  bool minimized = false;
  bool visible = true;           // window_visible
  bool track_occlusion = false;  // window_track_occlusion
  HPOWERNOTIFY display_notify = nullptr;  // display on and off, while tracked
  bool rendering = false;
  bool dead = false;
  bool mouse_inside = false;
  Cursor cursor = Cursor::Arrow;
  u8 buttons = 0;  // bit (1 << MouseButton) per held button
  // Presses so far of a click sequence (double click): the mouse's, and the touch contacts' and
  // pens' apart from it (a tap next to a click is no double click).
  struct ClickHistory {
    u8 clicks = 0;
    MouseButton button = MouseButton::None;
    u64 time = 0;
    POINT pt = {};
  };
  ClickHistory click, pointer_click;
  V2 mouse;
  // Touch contacts and pens down (WM_POINTER*): the button each one's press reported, and its last
  // sample (for a release or cancel the system no longer has details of).
  struct PointerPress {
    u32 id;
    MouseButton button;
    V2 pos;
    PointerInfo info;
  };
  static constexpr u32 kPointerPresses = 16;
  PointerPress pointer_presses[kPointerPresses];
  u32 pointer_count = 0;
  u16 high_surrogate = 0;
  // Input methods. What the app asks (window_set_ime_enabled, window_set_ime_rect) is kept here and
  // reaches IMM in ime_sync, after the frame or before a key is read: IMM calls go through TSF to
  // other processes and take milliseconds.
  bool composing = false;
  NativeImeSession ime_session = NativeImeSession::Idle;  // independent of UI preedit delivery
  u64 ime_sequence = 0;  // unique across windows, including windows destroyed since dispatch
  bool ime_enabled = true;     // what the app asked
  bool ime_associated = true;  // what IMM has: the window's default input context associated
  bool ime_switching = false;  // IMM can call the window procedure before confirming a switch
  u8 ime_failures = 0;         // failed associations wait for a key read, never an idle wake
  bool ime_dirty = false;      // ime_sync has work
  bool ime_rect_set = false;
  bool ime_placed = false;  // IMM's composition and candidate forms are at ime_rect
  i32 caret_height = 0;     // the hidden system caret input methods and magnifiers follow (0: none)
  POINT caret_pos = {};     // where it is (device px)
  Rect ime_rect;            // logical px
  // Drag and drop.
  bool drop_wanted = false;      // a drop target, registered with OLE once shown
  DropTarget* drop = nullptr;    // registered
  DropEffect drop_effect = DropNone;  // the app's answer to the drag event being emitted
  Array<String> drop_custom;
  // The frame's look (window_set_chrome): what DWM has.
  WindowChrome chrome;
  bool appeared = false;  // window_show uncloaked it: frame changes from then on need a repaint (Windows 10)
  // A title bar drawn by the app (TitleBar::Custom): the client area covers the title bar
  // (WM_NCCALCSIZE) and WM_NCHITTEST answers from the app's regions (logical px).
  bool custom = false;
  bool active = false;      // WM_NCACTIVATE
  bool maximized = false;   // WM_SIZE
  bool fullscreen = false;  // window_set_fullscreen: no frame, the monitor's rect
  bool nc_hover = false;    // the pointer is over one of the app's window buttons (non-client hits)
  bool nc_tracking = false; // TrackMouseEvent(TME_NONCLIENT) is on
  bool nc_pressed = false;  // a press on one of them holds the capture (it settles when released)
  bool caption_repaint = false;  // window_set_chrome's WM_NCACTIVATE round trip (no activation change)
  Array<HitRegion> regions;
  WINDOWPLACEMENT windowed = {};  // where fullscreen goes back to
  WindowFrame frame;              // the state last reported (EventKind::WindowState on changes)
  // WM_GETOBJECT (window_set_access_handler): the app's accessibility providers.
  Fn<bool(usize, isize, isize*)> access;
};

// Functions of DLLs loaded on first use (decltype keeps the real signatures).
struct ImmApi {
  bool tried;
  decltype(&ImmGetContext) GetContext;
  decltype(&ImmReleaseContext) ReleaseContext;
  decltype(&ImmGetCompositionStringW) GetCompositionStringW;
  decltype(&ImmSetCompositionWindow) SetCompositionWindow;
  decltype(&ImmSetCandidateWindow) SetCandidateWindow;
  decltype(&ImmAssociateContextEx) AssociateContextEx;
  decltype(&ImmNotifyIME) NotifyIME;
};
struct OleApi {
  bool tried;
  decltype(&OleInitialize) OleInitialize;
  decltype(&RegisterDragDrop) RegisterDragDrop;
  decltype(&RevokeDragDrop) RevokeDragDrop;
  decltype(&ReleaseStgMedium) ReleaseStgMedium;
  decltype(&CoInitializeEx) CoInitializeEx;
  decltype(&CoUninitialize) CoUninitialize;
  decltype(&CoCreateInstance) CoCreateInstance;
  decltype(&CoTaskMemAlloc) CoTaskMemAlloc;
  decltype(&CoTaskMemFree) CoTaskMemFree;
  decltype(&DoDragDrop) DoDragDrop;
  decltype(&OleGetClipboard) OleGetClipboard;
};
// The pointer queries (user32). Tests replace them; null until the first touch or pen message.
struct PointerApi {
  decltype(&GetPointerType) GetPointerType;
  decltype(&GetPointerTouchInfo) GetPointerTouchInfo;
  decltype(&GetPointerPenInfo) GetPointerPenInfo;
};
struct ShellApi {
  bool tried;
  decltype(&SHCreateItemFromParsingName) SHCreateItemFromParsingName;
  decltype(&ShellExecuteW) ShellExecuteW;
  decltype(&SHOpenFolderAndSelectItems) SHOpenFolderAndSelectItems;
  decltype(&ILCreateFromPathW) ILCreateFromPathW;
  decltype(&ILFree) ILFree;
  decltype(&SHGetKnownFolderPath) SHGetKnownFolderPath;
};

struct ClipSnapshot;

static struct {
  HINSTANCE instance;
  Window* windows;
  u32 sweep_hold;  // nested dispatch frames holding Window*: sweep_dead_windows waits until 0
  bool quit;
  i32 exit_code;
  int show_cmd;  // how the launcher asked to show the first window (STARTUPINFO)
  HCURSOR cursors[(int)Cursor::Count];
  Key keymap[256];
  HANDLE wake;  // signaled by post()
  SRWLOCK post_lock;
  Array<Fn<void()>> posted;  // guarded by post_lock
  Array<Fn<void()>> running;
  ImmApi imm;
  bool ime_dirty;           // a window's input method state waits for ime_sync
  u64 ime_switch_at;        // input methods turn on or off by then at the latest (0: none waits)
  u64 ime_switch_wait_ns;   // tests replace it (0: IME_SWITCH_WAIT_NS)
  bool (*keys_waiting)();   // tests replace it (null: the thread's input queue holds keys)
  OleApi ole;
  ShellApi shell;
  PointerApi pointer_api;
  int ole_state;   // OleInitialize on the main thread: 0 not yet, 1 done, -1 failed
  HWND clip_hwnd;  // message-only window that owns what the app puts on the clipboard
  struct {
    UINT html, png, exclude, history, cloud, drop_effect, performed, logical, pasted;
  } cf;
  bool test_clipboard;  // util::test_private_clipboard: writes stay out of clipboard history
  ClipSnapshot* clip_saved;
  // Occlusion (window_track_occlusion): the WinEvent hooks while windows track, the location hook
  // while a tracked window is covered, how many track, the visibility is stale (an event came), the
  // displays are off.
  HWINEVENTHOOK occl_hooks[5];
  HWINEVENTHOOK occl_location;
  u32 occl_tracking;
  bool occl_stale;
  bool display_off;
  // The message loop's waits that ended (a message, a wake, a timeout), of them the timeouts (a
  // timed frame, an input method switch), the occlusion hooks' events (other windows' changes).
  u64 loop_wakes, loop_timeouts, occl_events;
  // System theme: read at the first system_theme() call, then on the OS's change messages. They
  // reach windows only: without a live window since the last read, the next call reads it again.
  SystemTheme theme;
  bool theme_read;
  bool theme_current;           // read while a live window existed, and one has ever since
  SystemTheme (*read_theme)();  // tests replace it
  u32 dwm_sets;                 // DwmSetWindowAttribute calls window_set_chrome made (tests)
  DWORD os_build;               // RtlGetVersion's build number, once asked (0: not yet)
  // Windows 10: the user shows the accent on title bars and window borders (DWM ColorPrevalence):
  // 0 not read since the last theme message, 1 no, 2 yes.
  u8 accent_borders;
  // The system menu's TrackPopupMenu (tests replace it: no menu on the desktop).
  BOOL (*track_menu)(HMENU, UINT, int, int, int, HWND, const RECT*);
  HANDLE clip_lock;     // tests: held while the clipboard is private (other test processes wait)
  int test_clip_tries;  // tests: a shorter wait for the clipboard to be put back
} g;

struct SweepGuard {
  SweepGuard() { g.sweep_hold++; }
  ~SweepGuard() { g.sweep_hold--; }
};

static const wchar_t kClassName[] = L"iw.window";
static constexpr UINT_PTR kSizeMoveTimer = 1;
static constexpr DWORD kStyle = WS_OVERLAPPEDWINDOW;
static constexpr DWORD kExStyle = 0;
// DWM window attributes newer than some SDKs: dark caption buttons and title (Windows 10 20H1+;
// 19 before that), the frame's colors (Windows 11).
static constexpr DWORD kDwmUseDarkMode = 20;
static constexpr DWORD kDwmUseDarkModeOld = 19;
static constexpr DWORD kDwmBorderColor = 34;
static constexpr DWORD kDwmCaptionColor = 35;
static constexpr DWORD kDwmTextColor = 36;
static constexpr COLORREF kDwmColorDefault = 0xFFFFFFFF;
static constexpr DWORD kWindows11Build = 22000;

// ---------------------------------------------------------------------------------------------
// Libraries loaded on first use

template<typename T> static bool sym(HMODULE m, const char* name, T* out) {
  *out = m ? (T)(void*)GetProcAddress(m, name) : nullptr;
  return *out != nullptr;
}

static bool load_imm() {
  ImmApi& f = g.imm;
  if (f.tried) return f.GetContext != nullptr;
  f.tried = true;
  HMODULE m = LoadLibraryW(L"imm32.dll");  // already mapped by user32: no load cost
  bool ok = sym(m, "ImmGetContext", &f.GetContext) && sym(m, "ImmReleaseContext", &f.ReleaseContext) &&
            sym(m, "ImmGetCompositionStringW", &f.GetCompositionStringW) &&
            sym(m, "ImmSetCompositionWindow", &f.SetCompositionWindow) && sym(m, "ImmSetCandidateWindow", &f.SetCandidateWindow) &&
            sym(m, "ImmAssociateContextEx", &f.AssociateContextEx) && sym(m, "ImmNotifyIME", &f.NotifyIME);
  if (!ok) f.GetContext = nullptr;
  return ok;
}

static bool load_ole() {
  OleApi& f = g.ole;
  if (f.tried) return f.CoCreateInstance != nullptr;
  f.tried = true;
  HMODULE m = LoadLibraryW(L"ole32.dll");
  bool ok = sym(m, "OleInitialize", &f.OleInitialize) && sym(m, "RegisterDragDrop", &f.RegisterDragDrop) &&
            sym(m, "RevokeDragDrop", &f.RevokeDragDrop) && sym(m, "ReleaseStgMedium", &f.ReleaseStgMedium) &&
            sym(m, "CoInitializeEx", &f.CoInitializeEx) && sym(m, "CoUninitialize", &f.CoUninitialize) &&
            sym(m, "CoCreateInstance", &f.CoCreateInstance) && sym(m, "CoTaskMemAlloc", &f.CoTaskMemAlloc) &&
            sym(m, "CoTaskMemFree", &f.CoTaskMemFree) && sym(m, "DoDragDrop", &f.DoDragDrop) &&
            sym(m, "OleGetClipboard", &f.OleGetClipboard);
  if (!ok) f.CoCreateInstance = nullptr;
  return ok;
}

static bool load_shell() {
  ShellApi& f = g.shell;
  if (f.tried) return f.ShellExecuteW != nullptr;
  f.tried = true;
  HMODULE m = LoadLibraryW(L"shell32.dll");
  bool ok = sym(m, "SHCreateItemFromParsingName", &f.SHCreateItemFromParsingName) && sym(m, "ShellExecuteW", &f.ShellExecuteW) &&
            sym(m, "SHOpenFolderAndSelectItems", &f.SHOpenFolderAndSelectItems) && sym(m, "ILCreateFromPathW", &f.ILCreateFromPathW) &&
            sym(m, "ILFree", &f.ILFree) && sym(m, "SHGetKnownFolderPath", &f.SHGetKnownFolderPath);
  if (!ok) f.ShellExecuteW = nullptr;
  return ok;
}

// OLE on the main thread (drag and drop needs a single-threaded apartment there).
static bool ole_init() {
  if (g.ole_state) return g.ole_state > 0;
  g.ole_state = -1;
  if (!load_ole()) return false;
  HRESULT hr = g.ole.OleInitialize(nullptr);
  if (FAILED(hr)) {
    log_info("platform: OleInitialize failed (0x%08lx), no drag and drop", (unsigned long)hr);
    return false;
  }
  g.ole_state = 1;
  return true;
}

// A heap copy of s as a null-terminated UTF-16 string (for worker threads, which have no scratch
// arena to spare).
static wchar_t* heap_wide(Str s) {
  int n = s.len() ? MultiByteToWideChar(CP_UTF8, 0, s.ptr, (int)s.len(), nullptr, 0) : 0;
  wchar_t* w = (wchar_t*)heap_alloc(((usize)n + 1) * sizeof(wchar_t));
  if (n) MultiByteToWideChar(CP_UTF8, 0, s.ptr, (int)s.len(), w, n);
  w[n] = 0;
  return w;
}

// ---------------------------------------------------------------------------------------------
// Events

static void build_keymap() {
  Key* m = g.keymap;
  for (int i = 0; i < 26; i++) m['A' + i] = (Key)((int)Key::A + i);
  for (int i = 0; i < 10; i++) m['0' + i] = (Key)((int)Key::Num0 + i);
  for (int i = 0; i < 24; i++) m[VK_F1 + i] = (Key)((int)Key::F1 + i);
  for (int i = 0; i < 10; i++) m[VK_NUMPAD0 + i] = (Key)((int)Key::Kp0 + i);
  m[VK_ESCAPE] = Key::Escape;
  m[VK_RETURN] = Key::Enter;
  m[VK_TAB] = Key::Tab;
  m[VK_BACK] = Key::Backspace;
  m[VK_INSERT] = Key::Insert;
  m[VK_DELETE] = Key::Delete;
  m[VK_LEFT] = Key::Left;
  m[VK_RIGHT] = Key::Right;
  m[VK_UP] = Key::Up;
  m[VK_DOWN] = Key::Down;
  m[VK_PRIOR] = Key::PageUp;
  m[VK_NEXT] = Key::PageDown;
  m[VK_HOME] = Key::Home;
  m[VK_END] = Key::End;
  m[VK_SPACE] = Key::Space;
  m[VK_CAPITAL] = Key::CapsLock;
  m[VK_SCROLL] = Key::ScrollLock;
  m[VK_NUMLOCK] = Key::NumLock;
  m[VK_SNAPSHOT] = Key::PrintScreen;
  m[VK_PAUSE] = Key::Pause;
  m[VK_APPS] = Key::Menu;
  m[VK_SHIFT] = m[VK_LSHIFT] = m[VK_RSHIFT] = Key::Shift;
  m[VK_CONTROL] = m[VK_LCONTROL] = m[VK_RCONTROL] = Key::Control;
  m[VK_MENU] = m[VK_LMENU] = m[VK_RMENU] = Key::Alt;
  m[VK_LWIN] = m[VK_RWIN] = Key::Super;
  m[VK_OEM_MINUS] = Key::Minus;
  m[VK_OEM_PLUS] = Key::Equal;
  m[VK_OEM_4] = Key::LeftBracket;
  m[VK_OEM_6] = Key::RightBracket;
  m[VK_OEM_5] = Key::Backslash;
  m[VK_OEM_1] = Key::Semicolon;
  m[VK_OEM_7] = Key::Apostrophe;
  m[VK_OEM_COMMA] = Key::Comma;
  m[VK_OEM_PERIOD] = Key::Period;
  m[VK_OEM_2] = Key::Slash;
  m[VK_OEM_3] = Key::Grave;
  m[VK_DECIMAL] = Key::KpDecimal;
  m[VK_DIVIDE] = Key::KpDivide;
  m[VK_MULTIPLY] = Key::KpMultiply;
  m[VK_SUBTRACT] = Key::KpSubtract;
  m[VK_ADD] = Key::KpAdd;
}

static u8 current_mods() {
  u8 m = 0;
  if (GetKeyState(VK_SHIFT) & 0x8000) m |= ModShift;
  if (GetKeyState(VK_CONTROL) & 0x8000) m |= ModCtrl;
  if (GetKeyState(VK_MENU) & 0x8000) m |= ModAlt;
  if ((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) m |= ModSuper;
  return m;
}

// CreateWindowEx and SetWindowPos send messages synchronously, so without the shown check the app
// would get events for a window it has not finished setting up (no GPU backend yet).
static u64 next_ime_id() {
  static thread_local u64 next;
  return ++next;
}

bool ime_detail::live_sequence(u64 sequence) {
  for (Window* w = g.windows; w; w = w->next)
    if (w->ime_sequence == sequence) return !w->dead;
  return false;
}

static void emit(Window* w, Event e, ime_detail::Batch* result_batch = nullptr, bool first = false) {
  if (w->dead || !w->shown) return;
  SweepGuard sweep_guard;
  e.time = time_ns();
  if (e.kind != EventKind::Text) {
    w->app->on_event(w, e);
    return;
  }
  ime_detail::Scope scope(e, result_batch, first, w->ime_sequence);
  w->app->on_event(w, e);
}

static void emit_text(Window* w, u32 cp, u8 mods, ime_detail::Batch* batch = nullptr, bool first = false) {
  char buf[4];
  u32 n = utf8_encode(cp, buf);
  emit(w, {.kind = EventKind::Text, .mods = mods, .codepoint = cp, .text = Str(buf, n)}, batch, first);
}

static void ime_sync_all(bool do_switch, bool key_read = false);

static void frame(Window* w, u64 due_time = 0) {
  if (w->rendering || w->dead || !w->shown || w->minimized) return;
  SweepGuard sweep_guard;
  bool wake = w->requests.take_wake(due_time);
  w->rendering = true;
  {
    PostedHold hold;  // a modal loop inside the frame runs no posted task
    w->counts.dispatch(w, wake, w->app, w->dead);
  }
  w->rendering = false;
  ime_sync_all(false);  // what the frame changed for input methods, after its present
}

static V2 client_pos(Window* w, LPARAM lp) { return {(f32)GET_X_LPARAM(lp) / w->scale, (f32)GET_Y_LPARAM(lp) / w->scale}; }

static u8 button_bit(MouseButton b) { return (u8)(1u << (u32)b); }

static u8 count_click(Window* w, Window::ClickHistory& h, MouseButton b, LPARAM lp) {
  u64 now = time_ns();
  POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
  UINT dpi = GetDpiForWindow(w->hwnd);
  LONG cx = GetSystemMetricsForDpi(SM_CXDOUBLECLK, dpi) / 2;
  LONG cy = GetSystemMetricsForDpi(SM_CYDOUBLECLK, dpi) / 2;
  u64 limit = (u64)GetDoubleClickTime() * 1000000ull;
  bool repeat = b == h.button && now - h.time <= limit && abs(pt.x - h.pt.x) <= cx && abs(pt.y - h.pt.y) <= cy;
  h.clicks = repeat ? (u8)min(h.clicks + 1, 255) : 1;
  h.button = b;
  h.time = now;
  h.pt = pt;
  return h.clicks;
}

// Touch contacts and pens (WM_POINTER*). The mouse keeps its classic messages (no
// EnableMouseInPointer): mouse and touchpad pointers go to DefWindowProc, which sends them. A
// handled pointer message returns 0, so the system promotes no mouse message from it.
static void pointer_forget(Window* w, u32 i) { w->pointer_presses[i] = w->pointer_presses[--w->pointer_count]; }

// A contact's press ends (released or cancelled) at its last sample: a touch contact's hover ends
// with it (no WM_POINTERLEAVE is guaranteed after a cancel or a lost capture).
static void pointer_end(Window* w, u32 slot, EventKind kind, u8 mods) {
  Window::PointerPress p = w->pointer_presses[slot];
  pointer_forget(w, slot);
  emit(w, {.kind = kind, .mods = mods, .button = p.button, .pos = p.pos, .pointer = p.info});
  if (p.info.type == PointerType::Touch || kind == EventKind::MouseCancel)
    emit(w, {.kind = EventKind::MouseLeave, .mods = mods, .pos = p.pos, .pointer = p.info});
}

static bool pointer_input(Window* w, UINT msg, WPARAM wp) {
  u32 id = GET_POINTERID_WPARAM(wp);
  u32 slot = w->pointer_count;
  for (u32 i = 0; i < w->pointer_count; i++)
    if (w->pointer_presses[i].id == id) slot = i;
  bool down = slot < w->pointer_count;
  if (msg == WM_POINTERCAPTURECHANGED) {
    // Another window took the contact: its press ends without a release.
    if (!down) return false;
    pointer_end(w, slot, EventKind::MouseCancel, current_mods());
    return true;
  }
  if (!g.pointer_api.GetPointerType) g.pointer_api = {GetPointerType, GetPointerTouchInfo, GetPointerPenInfo};
  PointerInfo info = {.id = id ? id : 0x80000000u};  // 0 is the mouse's
  POINTER_INPUT_TYPE type = PT_POINTER;
  POINTER_INFO pi = {};
  bool known = g.pointer_api.GetPointerType(id, &type);
  if (known && type == PT_PEN) {
    POINTER_PEN_INFO pen;
    known = g.pointer_api.GetPointerPenInfo(id, &pen);
    pi = pen.pointerInfo;
    info.type = PointerType::Pen;
    info.pen = (u8)((pen.penFlags & PEN_FLAG_BARREL ? PenBarrel : 0) | (pen.penFlags & PEN_FLAG_ERASER ? PenEraser : 0) |
                    (pen.penFlags & PEN_FLAG_INVERTED ? PenInverted : 0));
    bool contact = (pi.pointerFlags & POINTER_FLAG_INCONTACT) != 0;
    info.pressure = pen.penMask & PEN_MASK_PRESSURE ? (f32)pen.pressure / 1024.f : contact ? 0.5f : 0.f;
    if (pen.penMask & PEN_MASK_TILT_X) info.tilt.x = (f32)pen.tiltX;
    if (pen.penMask & PEN_MASK_TILT_Y) info.tilt.y = (f32)pen.tiltY;
  } else if (known && type == PT_TOUCH) {
    POINTER_TOUCH_INFO touch;
    known = g.pointer_api.GetPointerTouchInfo(id, &touch);
    pi = touch.pointerInfo;
    info.type = PointerType::Touch;
    info.pressure = touch.touchMask & TOUCH_MASK_PRESSURE ? (f32)touch.pressure / 1024.f : 0.5f;
  } else if (known) return false;  // the mouse or a touchpad: its classic messages follow
  bool cancelled = IS_POINTER_CANCELED_WPARAM(wp) || (known && (pi.pointerFlags & POINTER_FLAG_CANCELED));
  if (!known) {
    // The system retired the pointer already: a press tracked here still ends, once, at its last
    // sample; other messages of it carry nothing to report.
    if (!down) return false;
    if (msg == WM_POINTERUP) pointer_end(w, slot, cancelled ? EventKind::MouseCancel : EventKind::MouseUp, current_mods());
    return true;
  }
  if (cancelled) {
    // Palm rejection, a system gesture: the press ends without a release, nothing moves.
    if (down) pointer_end(w, slot, EventKind::MouseCancel, current_mods());
    return true;
  }
  POINT pt = pi.ptPixelLocation;  // screen device px
  ScreenToClient(w->hwnd, &pt);
  V2 pos = {(f32)pt.x / w->scale, (f32)pt.y / w->scale};
  u8 mods = current_mods();
  switch (msg) {
    case WM_POINTERDOWN: {
      if (down || w->pointer_count == Window::kPointerPresses) return true;
      // The pen's barrel button held while touching down is its secondary button (a context menu).
      MouseButton b = (pi.pointerFlags & POINTER_FLAG_SECONDBUTTON) || (info.pen & PenBarrel) ? MouseButton::Right
                                                                                              : MouseButton::Left;
      w->pointer_presses[w->pointer_count++] = {id, b, pos, info};
      u8 clicks = count_click(w, w->pointer_click, b, MAKELPARAM(pt.x, pt.y));
      emit(w, {.kind = EventKind::MouseDown, .mods = mods, .button = b, .clicks = clicks, .pos = pos, .pointer = info});
      return true;
    }
    case WM_POINTERUPDATE:
      // A contact pressed outside the window (or before a lost capture) reports nothing; a hovering pen moves.
      if (!down && (type == PT_TOUCH || (pi.pointerFlags & POINTER_FLAG_INCONTACT))) return true;
      if (down) {
        w->pointer_presses[slot].pos = pos;
        w->pointer_presses[slot].info = info;
      }
      emit(w, {.kind = EventKind::MouseMove, .mods = mods, .pos = pos, .pointer = info});
      return true;
    case WM_POINTERUP: {
      if (!down) return true;
      w->pointer_presses[slot].pos = pos;
      w->pointer_presses[slot].info = info;
      pointer_end(w, slot, EventKind::MouseUp, mods);
      return true;
    }
    case WM_POINTERLEAVE:
      // Still pressed: its up comes. A touch contact's hover ended with its release.
      if (down || type == PT_TOUCH) return true;
      emit(w, {.kind = EventKind::MouseLeave, .mods = mods, .pos = pos, .pointer = info});
      return true;
    default: return true;
  }
}

static Window* window_of(HWND hwnd) {
  for (Window* w = g.windows; w; w = w->next)
    if (w->hwnd == hwnd && !w->dead) return w;
  return nullptr;
}

// ---------------------------------------------------------------------------------------------
// Input methods (IMM32). The app draws the preedit, so the default composition window stays
// hidden; the candidate list is the input method's, placed next to window_set_ime_rect's caret.

// committed: the text the Text events after it carry (empty: the composition was cancelled).
static void ime_end(Window* w, Str committed = {}) {
  if (!w->composing) return;
  w->composing = false;
  emit(w, {.kind = EventKind::CompositionEnd, .text = util::ime_committed(scratch(), committed)});
}

// Committed text: a Text event per code point (control characters excepted, as for typing).
static void emit_committed(Window* w, Str s, u64 sequence) {
  ime_detail::Batch batch;
  bool first = true;
  for (usize i = 0; i < s.len() && !w->dead && sequence == w->ime_sequence && w->ime_session == NativeImeSession::Active;) {
    u32 cp;
    i += utf8_decode(s.ptr + i, s.len() - i, &cp);
    if (cp >= 32 && cp != 127) {
      emit_text(w, cp, 0, &batch, first);
      first = false;
    }
  }
}

// A composition string (GCS_COMPSTR, GCS_RESULTSTR) in scratch.
static u16* ime_string(HIMC himc, DWORD which, usize* n) {
  *n = 0;
  LONG bytes = g.imm.GetCompositionStringW(himc, which, nullptr, 0);
  if (bytes <= 0) return nullptr;
  u16* s = arena_array<u16>(scratch(), (usize)bytes / 2 + 1);
  bytes = g.imm.GetCompositionStringW(himc, which, s, (DWORD)bytes);
  *n = bytes > 0 ? (usize)bytes / 2 : 0;
  s[*n] = 0;
  return s;
}

// WM_IME_COMPOSITION. A result commits (CompositionEnd, then Text events); a composition string
// updates the preedit (CompositionStart first). Both may come in one message: the Japanese input
// method commits a clause and goes on composing the next.
static void ime_composition(Window* w, LPARAM flags) {
  if (w->ime_session == NativeImeSession::Cancelling || w->ime_session == NativeImeSession::Cancelled) return;
  bool accept_result = w->ime_session != NativeImeSession::AwaitPreedit;
  if ((!accept_result && !(flags & GCS_COMPSTR)) || !load_imm()) return;
  HWND hwnd = w->hwnd;
  HIMC himc = g.imm.GetContext(hwnd);
  if (!himc) return;
  ArenaScope scope(scratch());
  u64 sequence = w->ime_sequence;
  usize preedit_len = 0;
  u16* preedit = flags & GCS_COMPSTR ? ime_string(himc, GCS_COMPSTR, &preedit_len) : nullptr;
  // After a cancelled owner, a new IME key plus nonempty preedit identifies the new
  // sequence. A committed clause in that same message belongs to it; a bare result does not.
  accept_result |= preedit_len != 0;
  if (accept_result && (flags & GCS_RESULTSTR)) {
    w->ime_session = NativeImeSession::Active;
    usize n;
    u16* s = ime_string(himc, GCS_RESULTSTR, &n);
    Str result = util::utf16_to_utf8(scratch(), s, n);
    ime_end(w, result);
    if (n) emit_committed(w, result, sequence);
  }
  if (!w->dead && sequence == w->ime_sequence && (flags & GCS_COMPSTR)) {
    usize n = preedit_len;
    if (n || w->composing) {
      w->ime_session = NativeImeSession::Active;
      ImeStyle* styles = nullptr;
      if (n && g.imm.GetCompositionStringW(himc, GCS_COMPATTR, nullptr, 0) == (LONG)n) {
        u8* attrs = arena_array<u8>(scratch(), n);
        g.imm.GetCompositionStringW(himc, GCS_COMPATTR, attrs, (DWORD)n);
        styles = arena_array<ImeStyle>(scratch(), n);
        for (usize i = 0; i < n; i++) styles[i] = util::ime_style_of_imm_attr(attrs[i]);
      }
      LONG cursor = g.imm.GetCompositionStringW(himc, GCS_CURSORPOS, nullptr, 0);
      util::ImeText t = util::ime_text_utf16(scratch(), preedit, styles, n, cursor >= 0 ? (usize)cursor : n);
      if (!w->composing) {
        w->composing = true;
        emit(w, {.kind = EventKind::CompositionStart});
      }
      if (!w->dead && sequence == w->ime_sequence && w->composing)
        emit(w, {.kind = EventKind::CompositionUpdate, .text = t.text, .caret = t.caret, .segments = t.segments});
    }
  } else if (!w->dead && !(flags & GCS_RESULTSTR) && w->composing) {
    emit(w, {.kind = EventKind::CompositionUpdate});  // lParam 0: the composition string was emptied
  }
  g.imm.ReleaseContext(hwnd, himc);
}

static RECT ime_rect_px(Window* w) {
  RECT r = {(LONG)lroundf(w->ime_rect.x0 * w->scale), (LONG)lroundf(w->ime_rect.y0 * w->scale),
            (LONG)lroundf(w->ime_rect.x1 * w->scale), (LONG)lroundf(w->ime_rect.y1 * w->scale)};
  if (r.right <= r.left) r.right = r.left + 1;
  if (r.bottom <= r.top) r.bottom = r.top + 1;
  return r;
}

// The hidden system caret at the caret while the window has keyboard focus (input methods on):
// magnifiers follow it, and so do input methods that read GetCaretPos. A move costs tens of
// microseconds (caret location events), so only a move moves it.
static void ime_caret(Window* w) {
  if (!w->ime_enabled || !w->ime_rect_set || !w->hwnd || w->dead || GetFocus() != w->hwnd) return;
  RECT r = ime_rect_px(w);
  i32 h = r.bottom - r.top;
  bool created = false;
  if (w->caret_height != h) {
    if (w->caret_height) DestroyCaret();
    w->caret_height = CreateCaret(w->hwnd, nullptr, 1, h) ? h : 0;  // never shown
    created = true;
  }
  if (w->caret_height && (created || r.left != w->caret_pos.x || r.top != w->caret_pos.y)) {
    SetCaretPos(r.left, r.top);
    w->caret_pos = {r.left, r.top};
  }
}

static void ime_drop_caret(Window* w) {
  if (!w->caret_height) return;
  DestroyCaret();
  w->caret_height = 0;
}

// Places the candidate list at the caret. Several calls, as Chromium found: Chinese input methods
// follow CFS_CANDIDATEPOS, Japanese and Korean ones CFS_EXCLUDE, some the composition window's
// position. Each goes through TSF to the input method (a millisecond or more), and candidate lists
// show only while composing: placed when a composition starts (WM_IME_STARTCOMPOSITION) and when
// the caret moves during one. TSF input methods ask IMR_QUERYCHARPOSITION, answered with the
// caret of the moment.
static void ime_place(Window* w) {
  if (w->ime_placed || !w->ime_rect_set || !w->hwnd || w->dead || !load_imm()) return;
  HIMC himc = g.imm.GetContext(w->hwnd);
  if (!himc) return;
  w->ime_placed = true;
  RECT r = ime_rect_px(w);
  CANDIDATEFORM cand = {0, CFS_CANDIDATEPOS, {r.left, r.top}, {0, 0, 0, 0}};
  g.imm.SetCandidateWindow(himc, &cand);
  COMPOSITIONFORM comp = {CFS_POINT, {r.left, r.top}, {0, 0, 0, 0}};
  g.imm.SetCompositionWindow(himc, &comp);
  CANDIDATEFORM excl = {0, CFS_EXCLUDE, {r.left, r.top}, r};
  g.imm.SetCandidateWindow(himc, &excl);
  g.imm.ReleaseContext(w->hwnd, himc);
}

static void ime_mark(Window* w) {
  w->ime_dirty = true;
  g.ime_dirty = true;
}

// The longest a switch of input methods on or off waits for the app to be idle (an endless
// animation): the input language indicator follows within it.
static constexpr u64 IME_SWITCH_WAIT_NS = 500'000'000;

// Brings IMM to what the app asked: the system caret, the candidate list while composing, after
// the frame (its pixels do not wait). Turning input methods on or off (the context associated:
// milliseconds, TSF tells every text service of the focus change) happens with do_switch only: the
// app idle, a key about to be read (input methods take keys as they are read) or IME_SWITCH_WAIT_NS
// later, so an opening popover's animation does not pay for it and changes in between coalesce.
// First show also applies a pending disable before activating that window.
// Returns whether to arm the idle deadline. Failed switches stay dirty for the next key read
// instead: a missing input service must not keep an idle window awake.
static bool ime_sync(Window* w, bool do_switch, bool key_read = false) {
  w->ime_dirty = false;
  if (w->dead || !w->hwnd) return false;
  bool waits = false;
  if (w->ime_associated != w->ime_enabled) {
    if (do_switch && !w->ime_switching && (!w->ime_failures || key_read)) {
      bool wanted = w->ime_enabled;
      // A null context turns input methods off for the window; IACE_DEFAULT restores its own.
      w->ime_switching = true;
      bool ok = load_imm() && g.imm.AssociateContextEx(w->hwnd, nullptr, wanted ? IACE_DEFAULT : 0);
      w->ime_switching = false;
      if (w->dead) return false;
      if (ok) {
        w->ime_associated = wanted;
        w->ime_failures = 0;
      } else if (wanted == w->ime_enabled && w->ime_failures < 2) {
        ++w->ime_failures;
      }
    }
    if (w->ime_associated != w->ime_enabled) {
      ime_mark(w);
      waits = !w->ime_failures;
    }
  }
  if (!w->ime_enabled) {
    ime_drop_caret(w);
    return waits;
  }
  ime_caret(w);
  if (w->composing) ime_place(w);
  return waits;
}

static void ime_sync_all(bool do_switch, bool key_read) {
  if (!g.ime_dirty) return;
  g.ime_dirty = false;
  bool waits = false;
  for (Window* w = g.windows; w; w = w->next)
    if (w->ime_dirty && ime_sync(w, do_switch, key_read)) waits = true;
  if (!waits) g.ime_switch_at = 0;
  else if (!g.ime_switch_at) g.ime_switch_at = time_ns() + (g.ime_switch_wait_ns ? g.ime_switch_wait_ns : IME_SWITCH_WAIT_NS);
}

static bool ime_switch_due(u64 now) { return g.ime_switch_at && now >= g.ime_switch_at; }

static bool ime_switch_waits(bool keys) {
  for (Window* w = g.windows; w; w = w->next)
    if (!w->dead && w->hwnd && w->ime_associated != w->ime_enabled && !(keys && w->ime_failures >= 2)) return true;
  return false;
}

// Before the message loop reads a message: a key waiting in the input queue finds input methods as
// the app last asked (the click or Tab that focused a text input came before it). Returns the
// PeekMessage flags: while a switch waits, keys stay queued, so a key that arrives after the check
// (PeekMessage first dispatches sent messages: hooks, WM_GETOBJECT, WM_RENDERFORMAT) is read by the
// next read_message, after the switch, and never composes in the wrong element.
static UINT ime_before_read() {
  if (!g.ime_dirty) return PM_REMOVE;
  bool keys = g.keys_waiting ? g.keys_waiting() : (HIWORD(GetQueueStatus(QS_KEY)) & QS_KEY) != 0;
  if (keys) ime_sync_all(true, true);
  // Hold a key across a transient failure. If IMM keeps refusing, let the key through rather
  // than spinning on an unread key or locking the keyboard; the next key gets another attempt.
  return ime_switch_waits(keys) ? PM_REMOVE | ((QS_ALLINPUT & ~QS_KEY) << 16) : PM_REMOVE;
}

// IMR_QUERYCHARPOSITION: input methods (the TSF ones through IMM) ask where the composition is.
static LRESULT ime_char_position(Window* w, IMECHARPOSITION* cp) {
  if (!w->ime_rect_set || !cp || cp->dwSize < sizeof(IMECHARPOSITION)) return 0;
  RECT r = ime_rect_px(w);
  POINT pt = {r.left, r.top};
  ClientToScreen(w->hwnd, &pt);
  cp->pt = pt;
  cp->cLineHeight = (UINT)(r.bottom - r.top);
  GetClientRect(w->hwnd, &cp->rcDocument);
  MapWindowPoints(w->hwnd, nullptr, (POINT*)&cp->rcDocument, 2);
  return 1;
}

void window_set_ime_rect(Window* w, Rect caret) {
  if (w->dead || (w->ime_rect_set && caret == w->ime_rect)) return;
  w->ime_rect = caret;
  w->ime_rect_set = true;
  w->ime_placed = false;
  ime_mark(w);
}

void window_ime_finish(Window* w, bool commit) {
  w->ime_sequence = next_ime_id();
  if (w->ime_session == NativeImeSession::AwaitPreedit) w->ime_session = NativeImeSession::Cancelled;
  if (w->dead || w->ime_session != NativeImeSession::Active) return;
  w->ime_session = commit ? NativeImeSession::Idle : NativeImeSession::Cancelling;
  if (load_imm()) {
    HWND hwnd = w->hwnd;
    if (HIMC himc = g.imm.GetContext(hwnd)) {
      // The input method answers with WM_IME_COMPOSITION (the result) and WM_IME_ENDCOMPOSITION.
      g.imm.NotifyIME(himc, NI_COMPOSITIONSTR, commit ? CPS_COMPLETE : CPS_CANCEL, 0);
      g.imm.ReleaseContext(hwnd, himc);
    }
  }
  if (w->ime_session == NativeImeSession::Cancelling) w->ime_session = NativeImeSession::Cancelled;
  if (!w->dead) ime_end(w);  // in case it did not end the composition synchronously
}

void window_set_ime_enabled(Window* w, bool enabled) {
  if (w->dead || enabled == w->ime_enabled) return;
  if (!enabled) window_ime_finish(w, true);
  if (w->dead) return;
  w->ime_enabled = enabled;
  w->ime_failures = 0;
  ime_mark(w);
}

// ---------------------------------------------------------------------------------------------
// Clipboard formats: the clipboard and drag and drop data objects read through the same code.

static void register_formats() {
  if (g.cf.html) return;
  g.cf.html = RegisterClipboardFormatW(L"HTML Format");
  g.cf.png = RegisterClipboardFormatW(L"PNG");
  g.cf.exclude = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
  g.cf.history = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
  g.cf.cloud = RegisterClipboardFormatW(L"CanUploadToCloudClipboard");
  g.cf.drop_effect = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
  g.cf.performed = RegisterClipboardFormatW(CFSTR_PERFORMEDDROPEFFECT);
  g.cf.logical = RegisterClipboardFormatW(CFSTR_LOGICALPERFORMEDDROPEFFECT);
  g.cf.pasted = RegisterClipboardFormatW(CFSTR_PASTESUCCEEDED);
}

static UINT custom_format(Str type) {
  ArenaScope scope(scratch());
  return RegisterClipboardFormatW(utf8_to_wide(scratch(), type));
}

// One clipboard format of data as the clipboard and data objects hand it out.
struct ClipFormat {
  UINT cf = 0;
  Slice<const u8> bytes;
};

// The formats of d in the order the clipboard always had them, their bytes allocated from a.
// clipboard: the clipboard's extras (Preferred DropEffect with files: what pasting them does);
// drags leave the effect to the target and its modifier keys. False when a custom type could not
// be registered (the rest is there).
static bool encode_formats(const TransferData& d, Arena& a, bool clipboard, Array<ClipFormat>* out) {
  register_formats();
  if (d.text.len()) {
    usize n = 0;
    u16* w = util::utf8_to_utf16(a, util::lf_to_crlf(a, d.text), &n);
    out->push({CF_UNICODETEXT, {(const u8*)w, (n + 1) * 2}});
  }
  if (d.html.len()) {
    Str cf = util::cf_html_encode(a, d.html);
    char* z = arena_array<char>(a, cf.len() + 1);
    memcpy(z, cf.ptr, cf.len());
    z[cf.len()] = 0;  // readers take it as a C string
    out->push({g.cf.html, {(const u8*)z, cf.len() + 1}});
  }
  if (d.png.len) out->push({g.cf.png, d.png});
  if (d.files.len) {
    out->push({CF_HDROP, util::hdrop_encode(a, d.files)});
    if (clipboard) {
      u32* effect = arena_array<u32>(a, 1);
      *effect = util::preferred_effect_encode(d.files_effect);
      out->push({g.cf.drop_effect, {(const u8*)effect, sizeof *effect}});
    }
  }
  bool ok = true;
  for (const CustomData& c : d.custom) {
    UINT cf = custom_format(c.type);
    if (cf) out->push({cf, c.bytes});
    ok &= cf != 0;
  }
  return ok;
}

// Copies a global memory block into a (16-byte aligned, two zero bytes after the data).
static bool copy_global(HGLOBAL h, Arena& a, Slice<const u8>* out) {
  usize n = GlobalSize(h);
  const void* p = GlobalLock(h);
  if (!p) return false;
  u8* dst = (u8*)arena_alloc(a, n + 2, 16);
  memcpy(dst, p, n);
  dst[n] = dst[n + 1] = 0;
  GlobalUnlock(h);
  *out = {dst, n};
  return true;
}

// Formats offered by the clipboard (open) or by a drag's data object.
struct FormatSource {
  virtual bool has(UINT cf) = 0;
  // Copies the data of format cf into a. False when it is not offered.
  virtual bool get(UINT cf, Arena& a, Slice<const u8>* out) = 0;

 protected:
  ~FormatSource() = default;
};

struct ClipboardSource final : FormatSource {
  bool has(UINT cf) override { return IsClipboardFormatAvailable(cf) != 0; }
  bool get(UINT cf, Arena& a, Slice<const u8>* out) override {
    HANDLE h = GetClipboardData(cf);
    return h && copy_global((HGLOBAL)h, a, out);
  }
};

// Reads an IStream from its start into a.
static bool read_stream(IStream* s, Arena& a, Slice<const u8>* out) {
  STATSTG st = {};
  if (FAILED(s->Stat(&st, STATFLAG_NONAME)) || st.cbSize.QuadPart > (1ull << 30)) return false;
  LARGE_INTEGER zero = {};
  s->Seek(zero, STREAM_SEEK_SET, nullptr);
  usize n = (usize)st.cbSize.QuadPart;
  u8* dst = (u8*)arena_alloc(a, n + 2, 16);
  usize got = 0;
  while (got < n) {
    ULONG k = 0;
    if (FAILED(s->Read(dst + got, (ULONG)min<usize>(n - got, 1u << 30), &k)) || !k) break;
    got += k;
  }
  dst[got] = dst[got + 1] = 0;
  *out = {dst, got};
  return true;
}

struct DataObjectSource final : FormatSource {
  IDataObject* obj;
  explicit DataObjectSource(IDataObject* o) : obj(o) {}
  static FORMATETC format(UINT cf) { return {(CLIPFORMAT)cf, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL | TYMED_ISTREAM}; }
  bool has(UINT cf) override {
    FORMATETC f = format(cf);
    return obj->QueryGetData(&f) == S_OK;
  }
  bool get(UINT cf, Arena& a, Slice<const u8>* out) override {
    FORMATETC f = format(cf);
    STGMEDIUM m = {};
    if (obj->GetData(&f, &m) != S_OK) return false;
    bool ok = m.tymed == TYMED_HGLOBAL ? copy_global(m.hGlobal, a, out) : m.tymed == TYMED_ISTREAM && read_stream(m.pstm, a, out);
    g.ole.ReleaseStgMedium(&m);
    return ok;
  }
};

static u8 source_formats(FormatSource& s) {
  register_formats();
  u8 f = 0;
  if (s.has(CF_UNICODETEXT) || s.has(CF_TEXT)) f |= FormatText;
  if (s.has(g.cf.html)) f |= FormatHtml;
  if (s.has(g.cf.png) || s.has(CF_DIBV5) || s.has(CF_DIB)) f |= FormatPng;
  if (s.has(CF_HDROP)) f |= FormatFiles;
  return f;
}

static bool read_formats(FormatSource& s, Arena& a, TransferData* out, u8 formats, Slice<const Str> custom) {
  register_formats();
  *out = {};
  bool any = false;
  Slice<const u8> b;
  if (formats & FormatText) {
    Str t;
    if (s.get(CF_UNICODETEXT, a, &b)) {
      t = util::utf16_to_utf8(a, (const u16*)b.data, b.len / 2);
    } else if (s.get(CF_TEXT, a, &b)) {  // an old source: ANSI in the system code page
      int len = (int)strnlen((const char*)b.data, b.len);
      int n = len ? MultiByteToWideChar(CP_ACP, 0, (const char*)b.data, len, nullptr, 0) : 0;
      u16* w = (u16*)arena_alloc(a, ((usize)n + 1) * 2, 16);
      if (n) MultiByteToWideChar(CP_ACP, 0, (const char*)b.data, len, (wchar_t*)w, n);
      t = util::utf16_to_utf8(a, w, (usize)n);
    }
    out->text = util::normalize_newlines(a, t);
    any |= out->text.len() > 0;
  }
  if ((formats & FormatHtml) && s.get(g.cf.html, a, &b)) {
    util::CfHtml h;
    if (util::cf_html_decode(Str((const char*)b.data, b.len), &h)) out->html = util::sanitize_utf8(a, h.fragment);
    any |= out->html.len() > 0;
  }
  if (formats & FormatPng) {
    if (s.get(g.cf.png, a, &b)) out->png = b;
    else if (s.get(CF_DIBV5, a, &b) || s.get(CF_DIB, a, &b)) out->png = util::dib_to_png(a, b);
    any |= out->png.len > 0;
  }
  if ((formats & FormatFiles) && s.get(CF_HDROP, a, &b)) {
    out->files = util::hdrop_paths(a, b);
    any |= out->files.len > 0;
    if (out->files.len && s.get(g.cf.drop_effect, a, &b)) out->files_effect = util::preferred_effect_parse(b);
  }
  if (custom.len) {
    CustomData* cd = arena_array<CustomData>(a, custom.len);
    u32 n = 0;
    for (Str type : custom) {
      UINT cf = custom_format(type);
      if (!cf || !s.get(cf, a, &b)) continue;
      char* name = util::cstr_dup(a, type);
      cd[n++] = {Str(name, type.len()), b};
    }
    out->custom = {cd, n};
    any |= n > 0;
  }
  return any;
}

// ---------------------------------------------------------------------------------------------
// Drag and drop: an OLE drop target written by hand (IDropTarget), with the shell's drag image.

static u8 drag_mods(DWORD keys) {
  u8 m = 0;
  if (keys & MK_SHIFT) m |= ModShift;
  if (keys & MK_CONTROL) m |= ModCtrl;
  if (keys & MK_ALT) m |= ModAlt;
  if ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) m |= ModSuper;
  return m;
}

// The app's answer made one the source allows (copy, else move, else link).
static DropEffect resolve_effect(u8 want, u8 allowed) {
  if (!want) return DropNone;
  u8 both = want & allowed;
  if (both & DropCopy) return DropCopy;
  if (both & DropMove) return DropMove;
  if (both & DropLink) return DropLink;
  if (allowed & DropCopy) return DropCopy;
  if (allowed & DropMove) return DropMove;
  if (allowed & DropLink) return DropLink;
  return DropNone;
}

// The app's handlers may revoke the target (window_destroy, window_set_drop_target(w, false)),
// which releases the window's reference: each call holds one of its own until it returns.
struct Hold {
  IUnknown* p;
  explicit Hold(IUnknown* p) : p(p) { p->AddRef(); }
  ~Hold() { p->Release(); }
};

// Tells a data object's source a DROPEFFECT value in format cf (the shell's Performed DropEffect,
// Logical Performed DropEffect and Paste Succeeded protocols).
static void set_effect_data(IDataObject* obj, UINT cf, DWORD v) {
  HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, sizeof v);
  if (!h) return;
  void* p = GlobalLock(h);
  if (!p) {
    GlobalFree(h);
    return;
  }
  memcpy(p, &v, sizeof v);
  GlobalUnlock(h);
  FORMATETC f = {(CLIPFORMAT)cf, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
  STGMEDIUM m = {};
  m.tymed = TYMED_HGLOBAL;
  m.hGlobal = h;
  if (obj->SetData(&f, &m, TRUE) != S_OK) GlobalFree(h);  // taken: the object frees it
}

struct DropTarget final : IDropTarget {
  LONG refs = 1;
  Window* w = nullptr;  // null once revoked (the window is gone or takes no more drops)
  IDataObject* data = nullptr;
  IDropTargetHelper* helper = nullptr;  // the shell's drag image over our window
  bool helper_tried = false;
  bool imaging = false;  // the helper shows the drag image (its DragEnter came, not yet its end)
  u8 formats = 0, allowed = 0;
  DropEffect answer = DropNone;
  POINTL last_pt = {};
  DWORD last_keys = 0;

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IDropTarget)) {
      *out = static_cast<IDropTarget*>(this);
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refs); }
  ULONG STDMETHODCALLTYPE Release() override {
    LONG n = InterlockedDecrement(&refs);
    if (n == 0) {
      release_data();
      if (helper) helper->Release();
      heap_delete(this);
    }
    return (ULONG)n;
  }

  void release_data() {
    if (data) data->Release();
    data = nullptr;
  }

  bool helper_ready() {
    if (!helper_tried) {
      helper_tried = true;
      g.ole.CoCreateInstance(CLSID_DragDropHelper, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IDropTargetHelper),
                             (void**)&helper);
    }
    return helper != nullptr;
  }

  // Emits a drag event and returns the app's answer, made one the source allows. The handler may
  // revoke the target (w becomes null) or destroy the window: its memory lasts until the loop
  // sweeps it, so win stays readable. A drop the app took stands even if it then closed the
  // window; DragEnter and DragOver get no for an answer from a window that left the drag.
  DropEffect ask(EventKind kind, DWORD keys, POINTL pt, const TransferData* d) {
    Window* win = w;
    POINT p = {pt.x, pt.y};
    ScreenToClient(win->hwnd, &p);
    win->drop_effect = kind == EventKind::Drop ? answer : DropNone;
    emit(win, {.kind = kind,
               .mods = drag_mods(keys),
               .pos = {(f32)p.x / win->scale, (f32)p.y / win->scale},
               .formats = formats,
               .effects = allowed,
               .data = d});
    if (kind != EventKind::Drop && (w != win || win->dead)) return DropNone;
    return resolve_effect(win->drop_effect, allowed);
  }

  // The window is gone or takes no more drops: what is left of a drag gets no events.
  void revoke() {
    w = nullptr;
    if (imaging) helper->DragLeave();
    imaging = false;
    release_data();
  }

  HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* obj, DWORD keys, POINTL pt, DWORD* effect) override {
    Hold hold(this);
    SweepGuard sweep_guard;
    release_data();
    if (!w || w->dead || !obj) {
      *effect = DROPEFFECT_NONE;
      return S_OK;
    }
    data = obj;
    data->AddRef();
    DataObjectSource src(obj);
    formats = source_formats(src);
    allowed = (u8)(*effect & (DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK));
    last_pt = pt;
    last_keys = keys;
    answer = ask(EventKind::DragEnter, keys, pt, nullptr);
    *effect = answer;
    if (w && !w->dead && helper_ready()) {
      POINT p = {pt.x, pt.y};
      helper->DragEnter(w->hwnd, obj, &p, *effect);
      imaging = true;
    }
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE DragOver(DWORD keys, POINTL pt, DWORD* effect) override {
    Hold hold(this);
    SweepGuard sweep_guard;
    if (!w || w->dead || !data) {
      *effect = DROPEFFECT_NONE;
      return S_OK;
    }
    // OLE repeats DragOver while the pointer rests: the app hears only about changes.
    u8 now = (u8)(*effect & (DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK));
    if (pt.x != last_pt.x || pt.y != last_pt.y || keys != last_keys || now != allowed) {
      last_pt = pt;
      last_keys = keys;
      allowed = now;
      answer = ask(EventKind::DragOver, keys, pt, nullptr);
    }
    *effect = answer;
    if (imaging) {
      POINT p = {pt.x, pt.y};
      helper->DragOver(&p, *effect);
    }
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE DragLeave() override {
    Hold hold(this);
    SweepGuard sweep_guard;
    if (imaging) helper->DragLeave();
    imaging = false;
    if (w && data) emit(w, {.kind = EventKind::DragLeave});
    release_data();
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE Drop(IDataObject* obj, DWORD keys, POINTL pt, DWORD* effect) override {
    Hold hold(this);
    SweepGuard sweep_guard;
    DropEffect result = DropNone;
    bool optimized = false;
    if (w && !w->dead && obj) {
      allowed = (u8)(*effect & (DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK));
      ArenaScope scope(scratch());
      Str* custom = arena_array<Str>(scratch(), w->drop_custom.len);
      for (u32 i = 0; i < w->drop_custom.len; i++) custom[i] = w->drop_custom[i].str();
      TransferData d;
      DataObjectSource src(obj);
      read_formats(src, scratch(), &d, FormatAll, {custom, w->drop_custom.len});
      formats |= d.formats();
      result = ask(EventKind::Drop, keys, pt, &d);
      // Files the app moves are the app's to move (on a worker, after this returns): an optimized
      // move, so the source never deletes the originals, which a DROPEFFECT_MOVE would ask it to.
      optimized = result == DropMove && d.files.len;
    }
    *effect = optimized ? DROPEFFECT_NONE : result;
    if (optimized) {
      set_effect_data(obj, g.cf.performed, DROPEFFECT_NONE);
      set_effect_data(obj, g.cf.logical, DROPEFFECT_MOVE);
    }
    if (imaging) {
      POINT p = {pt.x, pt.y};
      helper->Drop(obj, &p, result);
    }
    imaging = false;
    release_data();
    return S_OK;
  }
};

static void drop_register(Window* w) {
  if (w->drop || w->dead || !w->drop_wanted || !ole_init()) return;
  DropTarget* t = heap_new<DropTarget>();
  t->w = w;
  HRESULT hr = g.ole.RegisterDragDrop(w->hwnd, t);  // OLE keeps its own reference
  if (FAILED(hr)) {
    log_info("platform: RegisterDragDrop failed (0x%08lx)", (unsigned long)hr);
    t->w = nullptr;
    t->Release();
    return;
  }
  w->drop = t;
}

static void drop_revoke(Window* w) {
  DropTarget* t = w->drop;
  if (!t) return;
  w->drop = nullptr;
  if (w->hwnd) g.ole.RevokeDragDrop(w->hwnd);
  t->revoke();
  t->Release();  // a call in progress (the app revoking from its handler) holds its own reference
}

void window_set_drop_target(Window* w, bool enabled, Slice<const Str> custom) {
  if (w->dead) return;
  w->drop_custom.clear();
  for (Str s : custom) w->drop_custom.push(String(s));
  w->drop_wanted = enabled;
  if (!enabled) drop_revoke(w);
  else if (w->shown) drop_register(w);  // otherwise window_show registers it after the first frame
}

void window_set_drop_effect(Window* w, DropEffect e) { w->drop_effect = e; }

// ---------------------------------------------------------------------------------------------
// Occlusion (window_track_occlusion)
//
// Flip model swap chains get no DXGI_STATUS_OCCLUDED for covered windows (measured: Present1
// returns S_OK under an opaque topmost window), so the windows above are checked, the way
// Chromium's native window occlusion tracker does: a window shows unless it is minimized, cloaked
// (another virtual desktop), the displays are off, the input desktop is not this one (lock screen,
// secure desktop), or the visible opaque top-level windows above it in z-order cover its client
// area. See-through, so never covering: click-through windows, layered windows with alpha or a
// color key, windows with a complex or empty region, and popups and tool windows except the
// taskbar (menus, tooltips, overlays). Out of context WinEvent hooks (delivered to this thread by
// the message loop), the display power notification and the tracked window's own moves
// (WM_WINDOWPOSCHANGED) mark the result stale; it is computed again in the next loop pass and
// never on a timer, so an idle loop waits for nothing. A window above can move without any of the
// hooked events (restored from maximized by its title bar, moved by code): while a tracked window
// is covered, EVENT_OBJECT_LOCATIONCHANGE is hooked too, so the cover moving away is heard. It
// fires for every mouse move anywhere (the cursor is an object), so it is hooked only then; a
// visible window covered by a window moved that way counts as visible until the next hooked event
// (frames nobody sees, never a missed one).

// GUID_CONSOLE_DISPLAY_STATE (winnt.h declares it; no library defines it without INITGUID).
static const GUID kDisplayStateGuid = {0x6fe69556, 0x704a, 0x47a0, {0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47}};

static bool dwm_cloaked(HWND h) {
  DWORD cloaked = 0;
  return SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked;
}

static bool is_taskbar(HWND h) {
  static const wchar_t kPrimary[] = L"Shell_TrayWnd", kSecondary[] = L"Shell_SecondaryTrayWnd";
  wchar_t name[32];
  usize n = (usize)max(GetClassNameW(h, name, (int)IW_COUNT(name)), 0);
  return (n == IW_COUNT(kPrimary) - 1 && !memcmp(name, kPrimary, sizeof kPrimary - 2)) ||
         (n == IW_COUNT(kSecondary) - 1 && !memcmp(name, kSecondary, sizeof kSecondary - 2));
}

// Whether top-level window h hides what is below it; *bounds: its visible frame (screen px).
static bool covers(HWND h, RECT* bounds) {
  if (!IsWindowVisible(h) || IsIconic(h)) return false;
  LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
  if (ex & WS_EX_TRANSPARENT) return false;
  if (((ex & WS_EX_TOOLWINDOW) || (GetWindowLongPtrW(h, GWL_STYLE) & WS_POPUP)) && !is_taskbar(h)) return false;
  if (ex & WS_EX_LAYERED) {
    COLORREF key;
    BYTE alpha = 255;
    DWORD flags = 0;
    // Per-pixel alpha (UpdateLayeredWindow) has no attributes: see-through.
    if (!GetLayeredWindowAttributes(h, &key, &alpha, &flags) || (flags & LWA_COLORKEY) || ((flags & LWA_ALPHA) && alpha < 255))
      return false;
  }
  if (dwm_cloaked(h)) return false;
  // The frame without the invisible resize borders (Windows 10 and later draw none there).
  if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, bounds, sizeof *bounds)) && !GetWindowRect(h, bounds))
    return false;
  RECT shape;
  int region = GetWindowRgnBox(h, &shape);  // window coordinates
  if (region == COMPLEXREGION || region == NULLREGION) return false;
  if (region == SIMPLEREGION) {
    RECT r;
    GetWindowRect(h, &r);
    OffsetRect(&shape, r.left, r.top);
    IntersectRect(bounds, bounds, &shape);
  }
  return !IsRectEmpty(bounds);
}

// The input desktop is ours: false behind the lock screen and secure desktops (UAC).
static bool input_desktop() {
  HDESK d = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
  if (!d) return false;
  CloseDesktop(d);
  return true;
}

// Whether w shows on screen now.
static bool window_shows(Window* w) {
  HWND hwnd = w->hwnd;
  if (!hwnd || w->minimized || g.display_off || !IsWindowVisible(hwnd) || dwm_cloaked(hwnd) || !input_desktop())
    return false;
  RECT rc;
  GetClientRect(hwnd, &rc);
  MapWindowPoints(hwnd, nullptr, (POINT*)&rc, 2);
  if (rc.right <= rc.left || rc.bottom <= rc.top) return false;
  HRGN left = CreateRectRgnIndirect(&rc), cut = CreateRectRgn(0, 0, 0, 0);
  bool shows = true;
  for (HWND h = GetTopWindow(nullptr); h && h != hwnd; h = GetWindow(h, GW_HWNDNEXT)) {
    RECT b;
    if (!covers(h, &b)) continue;
    SetRectRgn(cut, b.left, b.top, b.right, b.bottom);
    if (CombineRgn(left, left, cut, RGN_DIFF) == NULLREGION) {
      shows = false;
      break;
    }
  }
  DeleteObject(cut);
  DeleteObject(left);
  return shows;
}

static void CALLBACK occlusion_event(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG object, LONG child, DWORD, DWORD) {
  g.occl_events++;
  // Shown, hidden, cloaked and moved objects: top-level windows only (not menus' items, carets,
  // the cursor...).
  bool object_event = event >= EVENT_OBJECT_SHOW;
  if (object_event && (object != OBJID_WINDOW || child != CHILDID_SELF || !hwnd || GetAncestor(hwnd, GA_ROOT) != hwnd)) return;
  g.occl_stale = true;
}

// EVENT_OBJECT_LOCATIONCHANGE, hooked while a tracked window is covered (see above).
static void occlusion_location_hook(bool on) {
  if (on && !g.occl_location) {
    g.occl_location = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, occlusion_event,
                                      0, 0, WINEVENT_OUTOFCONTEXT);
  } else if (!on && g.occl_location) {
    UnhookWinEvent(g.occl_location);
    g.occl_location = nullptr;
  }
}

static void occlusion_hooks(bool on) {
  static constexpr DWORD kRanges[][2] = {
      {EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND},
      {EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MINIMIZEEND},  // moves, Alt+Tab, minimize, restore
      {EVENT_SYSTEM_DESKTOPSWITCH, EVENT_SYSTEM_DESKTOPSWITCH},  // lock screen
      {EVENT_OBJECT_SHOW, EVENT_OBJECT_HIDE},
      {EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED},  // virtual desktops
  };
  static_assert(IW_COUNT(kRanges) == IW_COUNT(g.occl_hooks));
  for (u32 i = 0; i < IW_COUNT(kRanges); i++) {
    if (on && !g.occl_hooks[i]) {
      g.occl_hooks[i] = SetWinEventHook(kRanges[i][0], kRanges[i][1], nullptr, occlusion_event, 0, 0, WINEVENT_OUTOFCONTEXT);
    } else if (!on && g.occl_hooks[i]) {
      UnhookWinEvent(g.occl_hooks[i]);
      g.occl_hooks[i] = nullptr;
    }
  }
}

// The location hook runs while a tracked window is covered (not minimized: it shows again by an
// event of its own).
static void occlusion_follow_moves() {
  bool covered = false;
  for (Window* w = g.windows; w; w = w->next) covered |= w->track_occlusion && !w->dead && !w->visible && !w->minimized;
  occlusion_location_hook(covered);
}

static void set_visible(Window* w, bool visible) {
  if (w->visible == visible) return;
  w->visible = visible;
  occlusion_follow_moves();
  emit(w, {.kind = EventKind::Visibility});
}

// Starts or stops following w: the hooks run while any window is followed, the display power
// notification (WM_POWERBROADCAST, sent at once with the current state) per window.
static void occlusion_track(Window* w, bool on) {
  w->track_occlusion = on;
  g.occl_tracking += on ? 1 : (u32)-1;
  occlusion_hooks(g.occl_tracking > 0);
  occlusion_follow_moves();
  if (!g.occl_tracking) g.display_off = false;  // nobody hears about it now: the next one asks again
  if (on && w->hwnd) {
    w->display_notify = RegisterPowerSettingNotification(w->hwnd, &kDisplayStateGuid, DEVICE_NOTIFY_WINDOW_HANDLE);
  } else if (!on && w->display_notify) {
    UnregisterPowerSettingNotification(w->display_notify);
    w->display_notify = nullptr;
  }
}

// GUID_CONSOLE_DISPLAY_STATE changed (WM_POWERBROADCAST): 0 off, 1 on, 2 dimmed.
static void display_state(const POWERBROADCAST_SETTING* s) {
  if (!s || memcmp(&s->PowerSetting, &kDisplayStateGuid, sizeof(GUID)) || s->DataLength < sizeof(DWORD)) return;
  DWORD state;
  memcpy(&state, s->Data, sizeof state);
  g.display_off = state == 0;
  g.occl_stale = true;
}

// The windows tracking occlusion, checked again when an event made them stale.
static void occlusion_update() {
  if (!g.occl_tracking || !g.occl_stale) return;
  SweepGuard sweep_guard;
  g.occl_stale = false;
  for (Window* w = g.windows; w; w = w->next)
    if (w->track_occlusion && !w->dead) set_visible(w, window_shows(w));
}

// ---------------------------------------------------------------------------------------------
// Drag and drop: the source (OLE DoDragDrop with a data object and a drop source written here)

static void run_posted();
static constexpr UINT_PTR kDragTimer = 2;
static constexpr COLORREF kNoColorKey = 0xFFFFFFFF;  // CLR_NONE: the drag image has alpha

// A copy of a global memory block.
static HGLOBAL duplicate_global(HGLOBAL h) {
  if (!h) return nullptr;
  usize n = GlobalSize(h);
  if (!n) {
    if (GlobalFlags(h) == GMEM_INVALID_HANDLE) return nullptr;
    return GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 1);
  }
  const void* p = GlobalLock(h);
  if (!p) return nullptr;
  HGLOBAL c = GlobalAlloc(GMEM_MOVEABLE, n);
  if (c) {
    void* dst = GlobalLock(c);
    if (dst) {
      memcpy(dst, p, n);
      GlobalUnlock(c);
    } else {
      GlobalFree(c);
      c = nullptr;
    }
  }
  GlobalUnlock(h);
  return c;
}

static DWORD read_dword(HGLOBAL h) {
  DWORD v = 0;
  if (GlobalSize(h) >= sizeof v) {
    if (const void* p = GlobalLock(h)) {
      memcpy(&v, p, sizeof v);
      GlobalUnlock(h);
    }
  }
  return v;
}

struct FormatEnum final : IEnumFORMATETC {
  LONG refs = 1;
  Array<FORMATETC> list;
  u32 at = 0;

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IEnumFORMATETC)) {
      *out = static_cast<IEnumFORMATETC*>(this);
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refs); }
  ULONG STDMETHODCALLTYPE Release() override {
    LONG n = InterlockedDecrement(&refs);
    if (n == 0) heap_delete(this);
    return (ULONG)n;
  }
  HRESULT STDMETHODCALLTYPE Next(ULONG n, FORMATETC* out, ULONG* fetched) override {
    if (!out || (n > 1 && !fetched)) return E_INVALIDARG;
    ULONG k = 0;
    while (k < n && at < list.len) out[k++] = list[at++];
    if (fetched) *fetched = k;
    return k == n ? S_OK : S_FALSE;
  }
  HRESULT STDMETHODCALLTYPE Skip(ULONG n) override {
    u32 left = list.len - at;
    at += min<u32>(left, (u32)n);
    return n <= left ? S_OK : S_FALSE;
  }
  HRESULT STDMETHODCALLTYPE Reset() override {
    at = 0;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE Clone(IEnumFORMATETC** out) override {
    if (!out) return E_INVALIDARG;
    FormatEnum* e = heap_new<FormatEnum>();
    e->list.append(list.data, list.len);
    e->at = at;
    *out = e;
    return S_OK;
  }
};

// Refcounted owner for a stored STGMEDIUM so replacing a format in SetData does not free a
// shared non-HGLOBAL medium while a prior GetData consumer still holds it.
struct SharedMedium final : IUnknown {
  LONG refs = 1;
  STGMEDIUM medium = {};
  explicit SharedMedium(STGMEDIUM m) : medium(m) {}
  ~SharedMedium() { g.ole.ReleaseStgMedium(&medium); }
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
    if (!out) return E_POINTER;
    if (riid == __uuidof(IUnknown)) {
      *out = static_cast<IUnknown*>(this);
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refs); }
  ULONG STDMETHODCALLTYPE Release() override {
    LONG n = InterlockedDecrement(&refs);
    if (n == 0) heap_delete(this);
    return (ULONG)n;
  }
};

// The data of a drag: the formats of its TransferData (global memory, rendered when the drag
// starts), then whatever others set on it, kept and handed back: the shell's drag image (its
// helper stores it here, and drop targets read it from here) and what a target reports.
struct TransferObject final : IDataObject {
  struct Stored {
    FORMATETC format;
    SharedMedium* medium;
  };
  LONG refs = 1;
  Arena arena;
  Array<ClipFormat> formats;
  Array<Stored> stored;
  // What the target reported (the shell's Performed and Logical Performed DropEffect).
  bool has_performed = false, has_logical = false;
  DWORD performed = 0, logical = 0;

  ~TransferObject() {
    for (Stored& s : stored) s.medium->Release();
    arena_destroy(arena);
  }

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IDataObject)) {
      *out = static_cast<IDataObject*>(this);
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refs); }
  ULONG STDMETHODCALLTYPE Release() override {
    LONG n = InterlockedDecrement(&refs);
    if (n == 0) heap_delete(this);
    return (ULONG)n;
  }

  Stored* find_stored(CLIPFORMAT cf) {
    for (Stored& s : stored)
      if (s.format.cfFormat == cf) return &s;
    return nullptr;
  }
  const ClipFormat* find_format(CLIPFORMAT cf) const {
    for (const ClipFormat& c : formats)
      if (c.cf == cf) return &c;
    return nullptr;
  }

  HRESULT STDMETHODCALLTYPE GetData(FORMATETC* f, STGMEDIUM* m) override {
    if (!f || !m) return E_INVALIDARG;
    *m = {};
    if (f->dwAspect != DVASPECT_CONTENT) return DV_E_DVASPECT;
    if (Stored* s = find_stored(f->cfFormat)) {
      if (!(s->format.tymed & f->tymed)) return DV_E_TYMED;
      const STGMEDIUM& sm = s->medium->medium;
      if (sm.tymed == TYMED_HGLOBAL) {
        m->tymed = TYMED_HGLOBAL;
        m->hGlobal = duplicate_global(sm.hGlobal);
        return m->hGlobal ? S_OK : E_OUTOFMEMORY;
      }
      wchar_t* file_copy = nullptr;
      // ReleaseStgMedium always calls CoTaskMemFree(lpszFileName) for TYMED_FILE even with pUnkForRelease set.
      if (sm.tymed == TYMED_FILE && sm.lpszFileName) {
        usize bytes = (wcslen(sm.lpszFileName) + 1) * sizeof(wchar_t);
        file_copy = g.ole.CoTaskMemAlloc ? (wchar_t*)g.ole.CoTaskMemAlloc(bytes) : nullptr;
        if (!file_copy) return E_OUTOFMEMORY;
        memcpy(file_copy, sm.lpszFileName, bytes);
      }
      *m = sm;  // shared: ReleaseStgMedium releases s->medium instead of freeing the underlying medium
      if (file_copy) m->lpszFileName = file_copy;
      // ReleaseStgMedium still releases IStream/IStorage interfaces even with pUnkForRelease set.
      if (sm.tymed == TYMED_ISTREAM && sm.pstm) sm.pstm->AddRef();
      if (sm.tymed == TYMED_ISTORAGE && sm.pstg) sm.pstg->AddRef();
      m->pUnkForRelease = s->medium;
      s->medium->AddRef();
      return S_OK;
    }
    const ClipFormat* c = find_format(f->cfFormat);
    if (!c) return DV_E_FORMATETC;
    if (!(f->tymed & TYMED_HGLOBAL)) return DV_E_TYMED;
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, max<usize>(c->bytes.len, 1));
    if (!h) return E_OUTOFMEMORY;
    if (c->bytes.len) {
      void* dst = GlobalLock(h);
      if (!dst) {
        GlobalFree(h);
        return E_OUTOFMEMORY;
      }
      memcpy(dst, c->bytes.data, c->bytes.len);
      GlobalUnlock(h);
    }
    m->tymed = TYMED_HGLOBAL;
    m->hGlobal = h;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC*, STGMEDIUM*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC* f) override {
    if (!f) return E_INVALIDARG;
    if (f->dwAspect != DVASPECT_CONTENT) return DV_E_DVASPECT;
    if (Stored* s = find_stored(f->cfFormat)) return (s->format.tymed & f->tymed) ? S_OK : DV_E_TYMED;
    if (find_format(f->cfFormat)) return (f->tymed & TYMED_HGLOBAL) ? S_OK : DV_E_TYMED;
    return DV_E_FORMATETC;
  }
  HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC*, FORMATETC* out) override {
    if (out) out->ptd = nullptr;
    return E_NOTIMPL;
  }
  HRESULT STDMETHODCALLTYPE SetData(FORMATETC* f, STGMEDIUM* m, BOOL release) override {
    if (!f || !m) return E_INVALIDARG;
    STGMEDIUM own = *m;
    if (!release) {  // a copy of its own: only global memory can be copied here
      if (m->tymed != TYMED_HGLOBAL) return E_NOTIMPL;
      own.hGlobal = duplicate_global(m->hGlobal);
      own.pUnkForRelease = nullptr;
      if (!own.hGlobal) return E_OUTOFMEMORY;
    }
    if (own.tymed == TYMED_HGLOBAL && f->cfFormat == g.cf.performed) {
      has_performed = true;
      performed = read_dword(own.hGlobal);
    }
    if (own.tymed == TYMED_HGLOBAL && f->cfFormat == g.cf.logical) {
      has_logical = true;
      logical = read_dword(own.hGlobal);
    }
    FORMATETC format = *f;
    format.ptd = nullptr;  // the caller's
    format.tymed = own.tymed;
    SharedMedium* sm = heap_new<SharedMedium>(own);
    if (Stored* s = find_stored(f->cfFormat)) {
      SharedMedium* old = s->medium;
      s->format = format;
      s->medium = sm;
      old->Release();
    } else {
      stored.push({format, sm});
    }
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD dir, IEnumFORMATETC** out) override {
    if (!out) return E_INVALIDARG;
    *out = nullptr;
    if (dir != DATADIR_GET) return E_NOTIMPL;
    FormatEnum* e = heap_new<FormatEnum>();
    for (const ClipFormat& c : formats) e->list.push({(CLIPFORMAT)c.cf, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL});
    for (const Stored& s : stored)
      if (!find_format(s.format.cfFormat)) e->list.push(s.format);
    *out = e;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override { return OLE_E_ADVISENOTSUPPORTED; }
  HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }
  HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA**) override { return OLE_E_ADVISENOTSUPPORTED; }
};

// A data object of d (copied into the object's own memory: targets may hold it after the drag).
static TransferObject* transfer_object(const TransferData& d, bool clipboard) {
  TransferObject* o = heap_new<TransferObject>();
  TransferData copy = util::transfer_copy(o->arena, d);
  encode_formats(copy, o->arena, clipboard, &o->formats);
  return o;
}

// The drop source: the drag follows the button that started it. Escape or another button cancels
// (as in Explorer); releasing it drops.
struct DropSource final : IDropSource {
  LONG refs = 1;
  DWORD button = MK_LBUTTON;

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IDropSource)) {
      *out = static_cast<IDropSource*>(this);
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refs); }
  ULONG STDMETHODCALLTYPE Release() override {
    LONG n = InterlockedDecrement(&refs);
    if (n == 0) heap_delete(this);
    return (ULONG)n;
  }
  HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL escape, DWORD keys) override {
    if (escape || (keys & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON) & ~button)) return DRAGDROP_S_CANCEL;
    return (keys & button) ? S_OK : DRAGDROP_S_DROP;
  }
  HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) override { return DRAGDROP_S_USEDEFAULTCURSORS; }
};

// The shell's drag image from the app's pixels: a premultiplied BGRA DIB section handed to the
// drag source helper, which keeps it in the data object (where the shell's drop target helper,
// in Explorer and in our own windows, finds it).
static void set_drag_image(IDataObject* obj, const DragImage& img) {
  if (!img.rgba || !img.width || !img.height || img.stride < (usize)img.width * 4) return;
  IDragSourceHelper* helper = nullptr;
  if (FAILED(g.ole.CoCreateInstance(CLSID_DragDropHelper, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IDragSourceHelper),
                                    (void**)&helper)) ||
      !helper)
    return;
  BITMAPINFO bi = {};
  bi.bmiHeader.biSize = sizeof bi.bmiHeader;
  bi.bmiHeader.biWidth = (LONG)img.width;
  bi.bmiHeader.biHeight = -(LONG)img.height;  // top-down
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  HBITMAP bmp = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (bmp && bits) {
    u8* dst = (u8*)bits;
    for (u32 y = 0; y < img.height; y++) {
      const u8* s = img.rgba + (usize)y * img.stride;
      u8* d = dst + (usize)y * img.width * 4;
      for (u32 x = 0; x < img.width; x++, s += 4, d += 4) {
        u32 a = s[3];
        d[0] = (u8)((s[2] * a + 127) / 255);
        d[1] = (u8)((s[1] * a + 127) / 255);
        d[2] = (u8)((s[0] * a + 127) / 255);
        d[3] = (u8)a;
      }
    }
    SHDRAGIMAGE sh = {};
    sh.sizeDragImage = {(LONG)img.width, (LONG)img.height};
    sh.ptOffset = {img.offset.x, img.offset.y};
    sh.hbmpDragImage = bmp;
    sh.crColorKey = kNoColorKey;
    if (FAILED(helper->InitializeFromBitmap(&sh, obj))) DeleteObject(bmp);  // the helper owns it once taken
  } else if (bmp) {
    DeleteObject(bmp);
  }
  helper->Release();
}

// What the target of a drag did: DoDragDrop's effect, corrected by what the target reported
// through the data object (the shell's protocol: Performed DropEffect MOVE after copying, so the
// source deletes; NONE, with Logical Performed DropEffect MOVE, after moving the files itself).
static DragResult drag_result(HRESULT hr, DWORD effect, const TransferObject& o, DWORD allowed) {
  DragResult r;
  if (hr != DRAGDROP_S_DROP) return r;
  bool movable = (allowed & DROPEFFECT_MOVE) != 0;
  auto plain = [&](DWORD e) {
    if (e & DROPEFFECT_MOVE) {
      r.effect = DropMove;
      r.delete_source = true;
    } else if (e & DROPEFFECT_COPY) {
      r.effect = DropCopy;
    } else if (e & DROPEFFECT_LINK) {
      r.effect = DropLink;
    }
  };
  if (o.has_performed && o.performed != DROPEFFECT_NONE) {
    plain(o.performed);
  } else if (o.has_logical && (o.logical & DROPEFFECT_MOVE) && movable) {
    r.effect = DropMove;  // an optimized move: the target moved the data itself
  } else if (o.has_performed) {
    if (!o.has_logical && movable) r.effect = DropMove;  // NONE alone: the optimized move signal
    else if (o.has_logical) plain(o.logical & ~(DWORD)DROPEFFECT_MOVE);
  } else if (o.has_logical && !(o.logical & DROPEFFECT_MOVE)) {
    plain(o.logical);
  } else {
    plain(effect);
  }
  return r;
}

// OLE's modal drag loop runs instead of the app's: frames and posted tasks keep going on a timer.
// Windows destroyed meanwhile are swept by the app's loop once the drag is over.
static void drag_tick() {
  run_posted();
  u64 now = time_ns();
  for (Window* w = g.windows; w; w = w->next)
    if (!w->dead && w->requests.due(now)) frame(w, now);
}

bool drag_start(Window* w, const DragDesc& d, Fn<void(const DragResult&)> done) {
  if (w->dead || !ole_init()) return false;
  MouseButton b = (w->buttons & button_bit(MouseButton::Left))     ? MouseButton::Left
                  : (w->buttons & button_bit(MouseButton::Right))  ? MouseButton::Right
                  : (w->buttons & button_bit(MouseButton::Middle)) ? MouseButton::Middle
                                                                   : MouseButton::None;
  if (b == MouseButton::None) return false;
  TransferObject* obj = transfer_object(d.data, false);
  DropSource* src = heap_new<DropSource>();
  src->button = b == MouseButton::Left ? MK_LBUTTON : b == MouseButton::Right ? MK_RBUTTON : MK_MBUTTON;
  set_drag_image(obj, d.image);
  // The drag takes the button and the capture: no MouseUp for it.
  w->buttons &= (u8)~button_bit(b);
  if (!w->buttons) ReleaseCapture();
  HWND hwnd = w->hwnd;
  SetTimer(hwnd, kDragTimer, USER_TIMER_MINIMUM, nullptr);
  DWORD allowed = ((d.effects & DropCopy) ? DROPEFFECT_COPY : 0) | ((d.effects & DropMove) ? DROPEFFECT_MOVE : 0) |
                  ((d.effects & DropLink) ? DROPEFFECT_LINK : 0);
  DWORD effect = DROPEFFECT_NONE;
  HRESULT hr = g.ole.DoDragDrop(obj, src, allowed, &effect);
  KillTimer(hwnd, kDragTimer);
  struct Done {
    Fn<void(const DragResult&)> done;
    DragResult r;
  };
  Done* job = heap_new<Done>();
  job->done = done;
  job->r = drag_result(hr, effect, *obj, allowed);
  src->Release();
  obj->Release();
  post([job] {
    if (job->done) job->done(job->r);
    heap_delete(job);
  });
  return true;
}

// ---------------------------------------------------------------------------------------------
// System theme and window chrome

// The registry, DWM's accent color and two system parameters: about 0.1 ms. The registry
// functions come from KernelBase (loaded in every process), so the executable imports nothing new.
static SystemTheme read_system_theme() {
  using RegOpenKeyExProc = LSTATUS(WINAPI*)(HKEY, LPCWSTR, DWORD, REGSAM, PHKEY);
  using RegQueryValueExProc = LSTATUS(WINAPI*)(HKEY, LPCWSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
  using RegCloseKeyProc = LSTATUS(WINAPI*)(HKEY);
  HMODULE kernelbase = GetModuleHandleW(L"kernelbase.dll");
  auto reg_open = (RegOpenKeyExProc)(void*)GetProcAddress(kernelbase, "RegOpenKeyExW");
  auto reg_query = (RegQueryValueExProc)(void*)GetProcAddress(kernelbase, "RegQueryValueExW");
  auto reg_close = (RegCloseKeyProc)(void*)GetProcAddress(kernelbase, "RegCloseKey");
  SystemTheme t;
  if (!reg_open || !reg_query || !reg_close) return t;
  auto dword = [reg_query](HKEY key, const wchar_t* name, DWORD* out) {
    DWORD type = 0, size = sizeof *out;
    return reg_query(key, name, nullptr, &type, (LPBYTE)out, &size) == ERROR_SUCCESS && type == REG_DWORD;
  };
  HKEY key;
  DWORD v = 0;
  if (reg_open(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0, KEY_QUERY_VALUE,
               &key) == ERROR_SUCCESS) {
    if (dword(key, L"AppsUseLightTheme", &v)) t.dark = v == 0;
    if (dword(key, L"SystemUsesLightTheme", &v)) t.shell_dark = v == 0;
    reg_close(key);
  }
  bool accent = false;
  if (reg_open(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", 0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS) {
    if ((accent = dword(key, L"AccentColor", &v))) t.accent = util::color_from_abgr(v);
    reg_close(key);
  }
  DWORD argb = 0;
  BOOL opaque = FALSE;
  if (!accent && SUCCEEDED(DwmGetColorizationColor(&argb, &opaque))) t.accent = util::color_from_argb(argb);
  HIGHCONTRASTW hc = {};
  hc.cbSize = sizeof hc;
  if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0)) t.high_contrast = (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
  BOOL animations = TRUE;  // Settings > Accessibility > Visual effects > Animation effects
  if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0)) t.reduced_motion = !animations;
  return t;
}

// Whether a window hears of theme changes: the OS broadcasts them to top-level windows only.
static bool theme_watched() {
  for (Window* w = g.windows; w; w = w->next)
    if (!w->dead && w->hwnd) return true;
  return false;
}

SystemTheme system_theme() {
  if (!g.read_theme) g.read_theme = read_system_theme;
  // A change made while no window was there to hear of it went unseen: without a live window
  // since the last read (before the first window, after the last one closed), read it again.
  if (!g.theme_current) {
    g.theme = g.read_theme();
    g.theme_read = true;
    g.theme_current = theme_watched();  // from now on the change messages keep it current
  }
  return g.theme;
}

// A message said the theme may have changed: read it again and tell every window when it did.
// Every top-level window gets the broadcast; the first to see a change tells them all.
static void update_frame(Window* w);
static void theme_changed() {
  SweepGuard sweep_guard;
  g.accent_borders = 0;  // Windows 10: read again when a frame needs it
  if (g.theme_read) {  // else nobody asked yet: the first system_theme() reads it
    SystemTheme t = g.read_theme();
    g.theme_current = true;  // a window got the message
    if (!(t == g.theme)) {
      g.theme = t;
      for (Window* w = g.windows; w; w = w->next) emit(w, {.kind = EventKind::SystemTheme});
    }
  }
  for (Window* w = g.windows; w; w = w->next)  // Windows 10's top border, high contrast colors
    if (!w->dead) update_frame(w);
}

// The OS build (RtlGetVersion: GetVersionEx answers what the manifest declares).
static DWORD os_build() {
  if (g.os_build) return g.os_build;
  using RtlGetVersionProc = LONG(WINAPI*)(OSVERSIONINFOW*);
  auto get = (RtlGetVersionProc)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
  OSVERSIONINFOW v = {};
  v.dwOSVersionInfoSize = sizeof v;
  g.os_build = get && get(&v) == 0 && v.dwBuildNumber ? v.dwBuildNumber : 1;
  return g.os_build;
}

static COLORREF dwm_color(Color c) { return c.a ? RGB(c.r, c.g, c.b) : kDwmColorDefault; }

// A window starts with DWM's defaults, which a zero WindowChrome describes: only differences from
// what DWM has go out.
void window_set_chrome(Window* w, const WindowChrome& c) {
  if (w->dead || !w->hwnd) return;
  WindowChrome& old = w->chrome;
  bool dark_changed = c.dark != old.dark;
  if (dark_changed) {
    BOOL on = c.dark;
    g.dwm_sets++;
    if (FAILED(DwmSetWindowAttribute(w->hwnd, kDwmUseDarkMode, &on, sizeof on)))
      DwmSetWindowAttribute(w->hwnd, kDwmUseDarkModeOld, &on, sizeof on);  // Windows 10 before 20H1
  }
  // Windows 10 refuses these (E_INVALIDARG): its frame keeps the system's colors.
  const struct {
    DWORD attr;
    Color now, was;
  } colors[] = {{kDwmCaptionColor, c.caption, old.caption}, {kDwmTextColor, c.text, old.text}, {kDwmBorderColor, c.border, old.border}};
  for (const auto& k : colors) {
    COLORREF v = dwm_color(k.now);
    if (v == dwm_color(k.was)) continue;
    g.dwm_sets++;
    DwmSetWindowAttribute(w->hwnd, k.attr, &v, sizeof v);
  }
  old = c;
  // Windows 10 draws a shown window's caption in the new mode only at its next activation change or
  // resize (a frame change is not enough): a caption activation round trip that ends as the window
  // is (active or not) repaints it now, without touching activation or focus. Windows 11 repaints
  // by itself. (Untested on Windows 10.)
  if (dark_changed && w->appeared && !w->minimized && !w->custom && os_build() < kWindows11Build) {
    BOOL active = GetActiveWindow() == w->hwnd;
    w->caption_repaint = true;  // not an activation change
    SendMessageW(w->hwnd, WM_NCACTIVATE, !active, 0);
    SendMessageW(w->hwnd, WM_NCACTIVATE, active, 0);
    w->caption_repaint = false;
  }
}

// ---------------------------------------------------------------------------------------------
// A title bar drawn by the app

// The frame's resize border at a DPI (the sizing border and its padding): what a maximized window
// hangs off the monitor by on every side, and the band along the top edge of an app's title bar
// that resizes (the system's own title bar resizes from a band about as thick).
static i32 frame_border(UINT dpi) {
  return GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
}

// The window rect around client rect r: with an app's title bar the client area starts at the
// window's top (no caption, no top border).
static void adjust_rect(Window* w, RECT* r, UINT dpi) {
  LONG top = r->top;
  AdjustWindowRectExForDpi(r, kStyle, FALSE, kExStyle, dpi);
  if (w->custom) r->top = top;
}

// A maximized window covering a monitor whose taskbar hides itself keeps that taskbar from showing
// (Windows takes the window for a fullscreen app): the client area leaves the taskbar's edge 2 px.
// Only monitors without a reserved taskbar area ask the shell (shell32 loads then).
static void autohide_inset(HWND hwnd, RECT* c) {
  MONITORINFO mi = {};
  mi.cbSize = sizeof mi;
  if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) return;
  const RECT &m = mi.rcMonitor, &work = mi.rcWork;
  if (work.left != m.left || work.top != m.top || work.right != m.right || work.bottom != m.bottom) return;
  using AppBarProc = UINT_PTR(WINAPI*)(DWORD, APPBARDATA*);
  static AppBarProc appbar = (AppBarProc)(void*)GetProcAddress(LoadLibraryW(L"shell32.dll"), "SHAppBarMessage");
  if (!appbar) return;
  APPBARDATA d = {};
  d.cbSize = sizeof d;
  if (!(appbar(ABM_GETSTATE, &d) & ABS_AUTOHIDE)) return;
  constexpr i32 kEdge = 2;
  const UINT edges[] = {ABE_LEFT, ABE_TOP, ABE_RIGHT, ABE_BOTTOM};
  for (UINT e : edges) {
    APPBARDATA q = {};
    q.cbSize = sizeof q;
    q.uEdge = e;
    q.rc = m;
    if (!appbar(ABM_GETAUTOHIDEBAREX, &q)) continue;
    if (e == ABE_LEFT) c->left += kEdge;
    else if (e == ABE_TOP) c->top += kEdge;
    else if (e == ABE_RIGHT) c->right -= kEdge;
    else c->bottom -= kEdge;
  }
}

// Windows 10 draws the accent on window borders when the user chose it (Settings > Colors > title
// bars and window borders): DWM's ColorPrevalence, read once per theme message.
static bool accent_borders() {
  if (!g.accent_borders) {
    using RegGetValueProc = LSTATUS(WINAPI*)(HKEY, LPCWSTR, LPCWSTR, DWORD, LPDWORD, PVOID, LPDWORD);
    auto get = (RegGetValueProc)(void*)GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "RegGetValueW");
    DWORD v = 0, size = sizeof v;
    bool on = get && get(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"ColorPrevalence", RRF_RT_REG_DWORD,
                         nullptr, &v, &size) == ERROR_SUCCESS && v;
    g.accent_borders = on ? 2 : 1;
  }
  return g.accent_borders == 2;
}

static WindowFrame compute_frame(Window* w) {
  WindowFrame f;
  f.title_bar = w->custom ? TitleBar::Custom : TitleBar::System;
  f.active = w->active;
  f.fullscreen = w->fullscreen;
  f.maximized = w->maximized && !w->fullscreen;
  f.minimized = w->minimized;
  // Windows 10's top border went with the caption (Windows 11 draws a border around the window).
  if (w->custom && !f.maximized && !f.fullscreen && os_build() < kWindows11Build) {
    f.top_border = 1 / w->scale;
    if (w->active && accent_borders()) f.top_border_color = system_theme().accent;
  }
  if (w->custom) {
    f.caption_buttons = os_build() >= kWindows11Build ? CaptionButtons::Windows11 : CaptionButtons::Windows10;
    if (system_theme().high_contrast) {
      auto sys = [](int i) {
        DWORD c = GetSysColor(i);
        return Color{GetRValue(c), GetGValue(c), GetBValue(c), 255};
      };
      f.contrast_caption = sys(w->active ? COLOR_ACTIVECAPTION : COLOR_INACTIVECAPTION);
      f.contrast_caption_text = sys(w->active ? COLOR_CAPTIONTEXT : COLOR_INACTIVECAPTIONTEXT);
      f.contrast_highlight = sys(COLOR_HIGHLIGHT);
      f.contrast_highlight_text = sys(COLOR_HIGHLIGHTTEXT);
    }
  }
  return f;
}

// The window's state changed (maximized, active...): EventKind::WindowState when what
// window_frame says differs.
static void update_frame(Window* w) {
  WindowFrame f = compute_frame(w);
  if (f == w->frame) return;
  w->frame = f;
  emit(w, {.kind = EventKind::WindowState});
}

static bool nc_button(WPARAM hit) { return hit == HTMINBUTTON || hit == HTMAXBUTTON || hit == HTCLOSE; }

// WM_NCHITTEST inside the client area of an app's title bar (pt: client px): the band along the
// top resizes (not maximized), then the app's regions. Over the window buttons the band is as thin
// as over the system's own: they start floor(scale) px under the window's top (WM_GETTITLEBARINFOEX
// of a captioned window: 1 px at 150%; Chromium's caption buttons do the same), so their top edge
// still hovers, opens Snap Layouts and clicks. Elsewhere the band is the frame's thickness.
static LRESULT hit_code(Window* w, POINT pt) {
  V2 p = {((f32)pt.x + 0.5f) / w->scale, ((f32)pt.y + 0.5f) / w->scale};  // the pixel's center
  HitArea area = hit_area_at(w->regions.slice(), p);
  if (!w->maximized) {
    UINT dpi = GetDpiForWindow(w->hwnd);
    i32 band = frame_border(dpi);
    bool button = area == HitArea::Minimize || area == HitArea::Maximize || area == HitArea::Close;
    i32 top = button ? max(1, (i32)(dpi / USER_DEFAULT_SCREEN_DPI)) : band;
    if (pt.y < top) return pt.x < band ? HTTOPLEFT : pt.x >= w->size_px.x - band ? HTTOPRIGHT : HTTOP;
  }
  switch (area) {
    case HitArea::Client: break;
    case HitArea::Caption: return HTCAPTION;
    case HitArea::Minimize: return HTMINBUTTON;
    case HitArea::Maximize: return HTMAXBUTTON;
    case HitArea::Close: return HTCLOSE;
    case HitArea::SystemMenu: return HTSYSMENU;
  }
  return HTCLIENT;
}

// A non-client mouse message's position (screen px in lp) in the client area, logical px.
static V2 nc_pos(Window* w, LPARAM lp, POINT* client = nullptr) {
  POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
  ScreenToClient(w->hwnd, &pt);
  if (client) *client = pt;
  return {(f32)pt.x / w->scale, (f32)pt.y / w->scale};
}

// A press on the app's window buttons ended (its capture is gone; meanwhile the leave messages
// meant nothing): hover what the pointer is over now, the app's content or its buttons, or leave.
static void pointer_settle(Window* w) {
  w->nc_pressed = false;
  POINT pt;
  LRESULT hit = HTNOWHERE;
  if (GetCursorPos(&pt) && WindowFromPoint(pt) == w->hwnd) hit = SendMessageW(w->hwnd, WM_NCHITTEST, 0, MAKELPARAM(pt.x, pt.y));
  if (w->dead) return;
  if (hit == HTCLIENT) {
    if (!w->mouse_inside) {
      TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, w->hwnd, 0};
      TrackMouseEvent(&t);
      w->mouse_inside = true;
    }
    return;
  }
  if (nc_button((WPARAM)hit)) {
    w->nc_hover = true;
    if (!w->nc_tracking) {
      TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE | TME_NONCLIENT, w->hwnd, 0};
      TrackMouseEvent(&t);
      w->nc_tracking = true;
    }
    return;
  }
  w->nc_hover = false;
  w->mouse_inside = false;
  emit(w, {.kind = EventKind::MouseLeave, .mods = current_mods(), .pos = w->mouse});
}

// The system menu at pt (screen px), as DefWindowProc shows it on a right click on the caption:
// the items the window's state allows, the command posted.
static void system_menu(HWND hwnd, POINT pt) {
  HMENU m = GetSystemMenu(hwnd, FALSE);
  if (!m) return;
  bool max = IsZoomed(hwnd) != 0;
  auto enable = [m](UINT id, bool on) { EnableMenuItem(m, id, MF_BYCOMMAND | (on ? MF_ENABLED : MF_GRAYED)); };
  enable(SC_RESTORE, max);
  enable(SC_MOVE, !max);
  enable(SC_SIZE, !max);
  enable(SC_MINIMIZE, true);
  enable(SC_MAXIMIZE, !max);
  enable(SC_CLOSE, true);
  SetMenuDefaultItem(m, SC_CLOSE, FALSE);
  UINT align = GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
  auto track = g.track_menu ? g.track_menu : TrackPopupMenu;
  UINT cmd = (UINT)track(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | align, pt.x, pt.y, 0, hwnd, nullptr);
  if (cmd) PostMessageW(hwnd, WM_SYSCOMMAND, cmd, 0);
}

static void apply_fullscreen(Window* w, bool on) {
  if (w->dead || on == w->fullscreen) return;
  HWND hwnd = w->hwnd;
  LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
  if (on) {
    MONITORINFO mi = {};
    mi.cbSize = sizeof mi;
    w->windowed.length = sizeof w->windowed;
    if (!GetWindowPlacement(hwnd, &w->windowed) || !GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi))
      return;
    w->fullscreen = true;
    SetWindowLongPtrW(hwnd, GWL_STYLE, style & ~(LONG_PTR)WS_OVERLAPPEDWINDOW);
    const RECT& m = mi.rcMonitor;
    SetWindowPos(hwnd, HWND_TOP, m.left, m.top, m.right - m.left, m.bottom - m.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
  } else {
    w->fullscreen = false;
    SetWindowLongPtrW(hwnd, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
    SetWindowPlacement(hwnd, &w->windowed);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
  }
  if (!w->dead) update_frame(w);
}

// ---------------------------------------------------------------------------------------------
// Window procedure

static LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCCREATE) {
    auto* cs = (CREATESTRUCTW*)lp;
    auto* w = (Window*)cs->lpCreateParams;
    w->hwnd = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)w);
    return DefWindowProcW(hwnd, msg, wp, lp);
  }
  auto* w = (Window*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
  if (!w) return DefWindowProcW(hwnd, msg, wp, lp);
  SweepGuard sweep_guard;

  switch (msg) {
    case WM_CLOSE:
      emit(w, {.kind = EventKind::Close});
      return 0;  // DefWindowProc would destroy the window; the app decides
    case WM_QUERYENDSESSION:
      return TRUE;  // a sign-out or restart is never vetoed; WM_ENDSESSION says if it goes ahead
    case WM_ENDSESSION:
      // TRUE: the session ends, and the process may end once this returns, with no WM_CLOSE.
      // FALSE: another app vetoed, and the session goes on.
      if (wp) emit(w, {.kind = EventKind::EndSession});
      return 0;
    case WM_DESTROY:
      drop_revoke(w);  // OLE needs the window still alive
      ime_drop_caret(w);
      break;
    case WM_NCDESTROY:
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
      w->hwnd = nullptr;
      w->dead = true;
      if (!theme_watched()) g.theme_current = false;  // the last window: theme changes go unheard
      break;
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      BeginPaint(hwnd, &ps);
      EndPaint(hwnd, &ps);
      emit(w, {.kind = EventKind::Expose});
      if (w->requests.requested) frame(w);  // repaint now (restore from minimized, uncovered after a hang)
      return 0;
    }
    case WM_WINDOWPOSCHANGED:  // moved, sized or restacked: what covers it may differ (WM_SIZE follows)
      if (w->track_occlusion) g.occl_stale = true;
      break;
    case WM_SIZE: {
      w->minimized = wp == SIZE_MINIMIZED;
      if (!w->minimized) w->maximized = wp == SIZE_MAXIMIZED;  // a minimized window keeps the state it restores to
      update_frame(w);
      if (w->dead) return 0;
      if (w->minimized) {  // no frames while minimized, or the loop would spin on the request
        w->requests = {};
        set_visible(w, false);
        return 0;
      }
      if (!w->visible) set_visible(w, !w->track_occlusion || window_shows(w));  // restored
      V2i s = {(i32)LOWORD(lp), (i32)HIWORD(lp)};
      if (!(s == w->size_px)) {
        w->size_px = s;
        emit(w, {.kind = EventKind::Resize});
      }
      frame(w);  // synchronous, so live resizing never shows stale or stretched content
      return 0;
    }
    case WM_ENTERSIZEMOVE:
    case WM_ENTERMENULOOP:
      // DefWindowProc runs a modal loop while sizing or moving, TrackPopupMenu one while a menu is
      // open (the system menu): keep requested frames flowing.
      SetTimer(hwnd, kSizeMoveTimer, USER_TIMER_MINIMUM, nullptr);
      return 0;
    case WM_EXITSIZEMOVE:
    case WM_EXITMENULOOP:
      KillTimer(hwnd, kSizeMoveTimer);
      return 0;
    case WM_POWERBROADCAST:  // registered while occlusion is tracked
      if (wp == PBT_POWERSETTINGCHANGE) {
        display_state((const POWERBROADCAST_SETTING*)lp);
        return TRUE;
      }
      break;
    case WM_TIMER:
      if (wp == kSizeMoveTimer) {
        // The modal loop runs instead of the app's: a render thread's frame requests, the GPU taking over.
        run_posted();
        if (u64 now = time_ns(); !w->dead && w->requests.due(now)) frame(w, now);
        return 0;
      }
      if (wp == kDragTimer) {
        drag_tick();
        return 0;
      }
      break;
    case WM_DPICHANGED: {
      w->scale = (f32)HIWORD(wp) / 96.0f;
      emit(w, {.kind = EventKind::Scale});
      if (w->dead) return 0;
      update_frame(w);  // Windows 10's top border is one device pixel
      if (w->dead) return 0;
      const RECT* r = (const RECT*)lp;
      SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
      w->ime_placed = false;  // the same logical caret is elsewhere in device px
      ime_mark(w);
      return 0;
    }
    case WM_GETDPISCALEDSIZE:
      // The size Windows proposes for the new DPI counts a caption: an app's title bar is part of
      // the client area, which scales as a whole.
      if (w->custom && !w->fullscreen && !IsZoomed(hwnd)) {
        UINT dpi = (UINT)wp;
        f32 k = (f32)dpi / (w->scale * 96.0f);
        RECT r = {0, 0, (LONG)lroundf((f32)w->size_px.x * k), (LONG)lroundf((f32)w->size_px.y * k)};
        adjust_rect(w, &r, dpi);
        auto* s = (SIZE*)lp;
        s->cx = r.right - r.left;
        s->cy = r.bottom - r.top;
        return TRUE;
      }
      break;
    case WM_GETMINMAXINFO: {
      if (w->min_size.x <= 0 && w->min_size.y <= 0) break;
      UINT dpi = GetDpiForWindow(hwnd);
      RECT r = {0, 0, (LONG)(w->min_size.x * w->scale), (LONG)(w->min_size.y * w->scale)};
      adjust_rect(w, &r, dpi);
      auto* mm = (MINMAXINFO*)lp;
      mm->ptMinTrackSize = {r.right - r.left, r.bottom - r.top};
      return 0;
    }
    case WM_NCCALCSIZE:
      // An app's title bar: the system's frame on the sides and the bottom (its resize borders and
      // shadow), the client area up to the window's top. A maximized window hangs off the monitor
      // by the frame on every side: its client area starts at the monitor's top.
      if (w->custom && !w->fullscreen) {
        RECT* c = wp ? &((NCCALCSIZE_PARAMS*)lp)->rgrc[0] : (RECT*)lp;
        LONG top = c->top;
        LRESULT r = DefWindowProcW(hwnd, msg, wp, lp);
        if (r) return r;
        c->top = top;
        if (IsZoomed(hwnd)) {
          c->top += frame_border(GetDpiForWindow(hwnd));
          autohide_inset(hwnd, c);
        }
        return 0;
      }
      break;
    case WM_NCHITTEST:
      if (w->custom && !w->fullscreen) {
        LRESULT hit = DefWindowProcW(hwnd, msg, wp, lp);  // the system's borders: sides and bottom
        if (hit != HTCLIENT) return hit;
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd, &pt);
        return hit_code(w, pt);
      }
      break;
    case WM_NCACTIVATE:
      if (!w->caption_repaint) {
        w->active = wp != 0;
        update_frame(w);
      }
      // An app's title bar: nothing of the system's caption to repaint (Windows 10 would draw it
      // over the client area for a moment).
      if (w->custom) return DefWindowProcW(hwnd, msg, wp, -1);
      break;
    // The app's window buttons answer HTMINBUTTON, HTMAXBUTTON and HTCLOSE (the snap layouts
    // flyout follows HTMAXBUTTON), so the pointer over them arrives as non-client messages: they
    // become the app's mouse events. DefWindowProc must not see presses there (it would track them
    // and draw the system's buttons); the press captures the mouse, so the release arrives as a
    // client message wherever it happens.
    case WM_NCMOUSEMOVE:
      if (!w->custom) break;
      if (nc_button(wp)) {
        if (!w->nc_hover || !w->nc_tracking) {  // entering the buttons: (re)arm the leave
          TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE | TME_NONCLIENT, hwnd, 0};
          TrackMouseEvent(&t);
          w->nc_tracking = true;
        }
        w->nc_hover = true;
        w->mouse = nc_pos(w, lp);
        emit(w, {.kind = EventKind::MouseMove, .mods = current_mods(), .pos = w->mouse});
      } else if (w->nc_hover) {  // onto the caption or a border
        w->nc_hover = false;
        if (!w->mouse_inside) emit(w, {.kind = EventKind::MouseLeave, .mods = current_mods(), .pos = w->mouse});
      }
      break;  // DefWindowProc: Windows 11's snap layouts flyout over the maximize button
    case WM_NCMOUSELEAVE:
      w->nc_tracking = false;
      if (w->nc_hover && !w->nc_pressed) {
        w->nc_hover = false;
        // Into the client area, the client move came first (its leave tracking is on).
        if (!w->mouse_inside) emit(w, {.kind = EventKind::MouseLeave, .mods = current_mods(), .pos = w->mouse});
      }
      break;
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONDBLCLK:
      if (w->custom && nc_button(wp)) {
        POINT pt;
        w->mouse = nc_pos(w, lp, &pt);
        if (!w->buttons) SetCapture(hwnd);
        w->buttons |= button_bit(MouseButton::Left);
        w->nc_pressed = true;
        u8 clicks = count_click(w, w->click, MouseButton::Left, MAKELPARAM(pt.x, pt.y));
        emit(w, {.kind = EventKind::MouseDown, .mods = current_mods(), .button = MouseButton::Left, .clicks = clicks, .pos = w->mouse});
        return 0;
      }
      break;
    case WM_NCLBUTTONUP:
      if (w->custom && nc_button(wp)) {
        if (w->buttons & button_bit(MouseButton::Left)) {  // a capture lost on the way
          w->buttons &= (u8)~button_bit(MouseButton::Left);
          w->mouse = nc_pos(w, lp);
          emit(w, {.kind = EventKind::MouseUp, .mods = current_mods(), .button = MouseButton::Left, .pos = w->mouse});
        }
        return 0;
      }
      break;
    // A right click on an app's caption or icon: the system menu, as on the system's caption
    // (DefWindowProc shows none without the system's caption).
    case WM_NCRBUTTONUP:
      if (w->custom && (wp == HTCAPTION || wp == HTSYSMENU)) {
        system_menu(hwnd, {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
        return 0;
      }
      break;
    case WM_SETCURSOR:
      if (LOWORD(lp) == HTCLIENT) {
        SetCursor(w->cursor == Cursor::Hidden ? nullptr : g.cursors[(int)w->cursor]);
        return TRUE;
      }
      break;
    case WM_SETFOCUS:
      emit(w, {.kind = EventKind::FocusIn});
      if (!w->dead) ime_mark(w);  // the system caret comes back with the focus
      return 0;
    case WM_KILLFOCUS:
      w->ime_sequence = next_ime_id();
      ime_drop_caret(w);
      emit(w, {.kind = EventKind::FocusOut});
      if (w->ime_session == NativeImeSession::Active || w->ime_session == NativeImeSession::AwaitPreedit)
        w->ime_session = NativeImeSession::Cancelled;
      if (!w->dead) ime_end(w);  // input methods end compositions on focus loss; make sure
      return 0;
    case WM_MOUSEMOVE: {
      if (!w->mouse_inside && !w->nc_pressed) {  // (a press on a window button settles when it ends)
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&t);
        w->mouse_inside = true;
      }
      if (!w->nc_pressed) w->nc_hover = false;  // off the app's window buttons (their WM_NCMOUSELEAVE comes after)
      w->mouse = client_pos(w, lp);
      emit(w, {.kind = EventKind::MouseMove, .mods = current_mods(), .pos = w->mouse});
      return 0;
    }
    case WM_MOUSELEAVE:
      w->mouse_inside = false;
      // Onto the app's window buttons, their non-client move came first: the pointer is still the app's.
      if (!w->nc_hover && !w->nc_pressed) emit(w, {.kind = EventKind::MouseLeave, .mods = current_mods(), .pos = w->mouse});
      return 0;
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
    case WM_XBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
    case WM_MBUTTONUP:
    case WM_XBUTTONUP: {
      MouseButton b = msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP   ? MouseButton::Left
                      : msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP ? MouseButton::Right
                      : msg == WM_MBUTTONDOWN || msg == WM_MBUTTONUP ? MouseButton::Middle
                      : GET_XBUTTON_WPARAM(wp) == XBUTTON1           ? MouseButton::X1
                                                                     : MouseButton::X2;
      bool down = msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN || msg == WM_XBUTTONDOWN;
      w->mouse = client_pos(w, lp);
      if (down) {
        if (!w->buttons) SetCapture(hwnd);  // keep receiving moves while dragging outside the window
        w->buttons |= button_bit(b);
        u8 clicks = count_click(w, w->click, b, lp);
        emit(w, {.kind = EventKind::MouseDown, .mods = current_mods(), .button = b, .clicks = clicks, .pos = w->mouse});
      } else if (w->buttons & button_bit(b)) {
        w->buttons &= (u8)~button_bit(b);
        if (!w->buttons) ReleaseCapture();  // buttons is already clear, so WM_CAPTURECHANGED is a no-op
        emit(w, {.kind = EventKind::MouseUp, .mods = current_mods(), .button = b, .pos = w->mouse});
        if (!w->buttons && w->nc_pressed && !w->dead) pointer_settle(w);
      }
      return msg == WM_XBUTTONDOWN || msg == WM_XBUTTONUP ? TRUE : 0;
    }
    case WM_CAPTURECHANGED:
      if (w->buttons) {
        // Capture lost while buttons were held (alt-tab, a modal dialog): the press ends without a
        // release, so no drag gets stuck and nothing commits or clicks.
        w->buttons = 0;
        emit(w, {.kind = EventKind::MouseCancel, .mods = current_mods(), .pos = w->mouse});
        if (w->nc_pressed && !w->dead) pointer_settle(w);
      }
      return 0;
    case WM_POINTERDOWN:
    case WM_POINTERUPDATE:
    case WM_POINTERUP:
    case WM_POINTERLEAVE:
    case WM_POINTERCAPTURECHANGED:
      if (pointer_input(w, msg, wp)) return 0;
      break;
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL: {
      POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};  // screen coordinates for wheel messages
      ScreenToClient(hwnd, &pt);
      i32 delta = GET_WHEEL_DELTA_WPARAM(wp);
      f32 notches = (f32)delta / WHEEL_DELTA;
      emit(w, {.kind = EventKind::Wheel,
               .mods = current_mods(),
               .precise = delta % WHEEL_DELTA != 0,
               .pos = {(f32)pt.x / w->scale, (f32)pt.y / w->scale},
               .wheel = msg == WM_MOUSEWHEEL ? V2{0, notches} : V2{notches, 0}});
      return 0;
    }
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
    case WM_KEYUP:
    case WM_SYSKEYUP: {
      bool down = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
      // VK_PROCESSKEY: the input method took the key (Enter commits a composition, it is not a line
      // break), so the app does not see it.
      if (wp == VK_PROCESSKEY) {
        // A preedit with no START can follow a key taken by the IME. Until that key, even
        // nonempty strings may still be queued replies from the previous field.
        if (down && w->ime_enabled) {
          if (w->ime_session == NativeImeSession::Idle) w->ime_session = NativeImeSession::Active;
          else if (w->ime_session == NativeImeSession::Cancelled) w->ime_session = NativeImeSession::AwaitPreedit;
        }
        return 0;
      }
      Key key = g.keymap[wp & 0xFF];
      if (wp == VK_RETURN && (HIWORD(lp) & KF_EXTENDED)) key = Key::KpEnter;
      emit(w, {.kind = down ? EventKind::KeyDown : EventKind::KeyUp,
               .mods = current_mods(),
               .key = key,
               .repeat = down && (lp & (1 << 30)) != 0});
      // Only Alt+F4 goes to DefWindowProc. Everything else is swallowed so Alt or F10 never enter
      // the modal menu loop (which would freeze rendering until the next key).
      if (msg == WM_SYSKEYDOWN && wp == VK_F4) break;
      return 0;
    }
    case WM_CHAR: {
      u32 c = (u32)wp;
      if (c >= 0xD800 && c <= 0xDBFF) {
        w->high_surrogate = (u16)c;
        return 0;
      }
      if (c >= 0xDC00 && c <= 0xDFFF) {
        if (!w->high_surrogate) return 0;
        c = 0x10000 + (((u32)w->high_surrogate - 0xD800) << 10) + (c - 0xDC00);
      }
      w->high_surrogate = 0;
      if (c < 32 || c == 127) return 0;  // control characters arrive as KeyDown
      emit_text(w, c, current_mods());
      return 0;
    }
    case WM_SYSCHAR:
      if (wp == ' ') break;  // Alt+Space opens the system menu
      return 0;
    case WM_IME_SETCONTEXT:
      lp &= ~(LPARAM)ISC_SHOWUICOMPOSITIONWINDOW;  // the app draws the preedit; candidates stay
      break;
    case WM_IME_STARTCOMPOSITION:
      // Before the input method shows anything: its windows go to the caret. Always placed: the
      // thread's default input context is every window's, another may have placed it since.
      if (w->ime_session == NativeImeSession::Cancelling) return 0;
      w->ime_sequence = next_ime_id();
      w->ime_session = NativeImeSession::Active;
      w->ime_placed = false;
      ime_caret(w);
      ime_place(w);
      return 0;  // no default composition window; CompositionStart comes with the first text
    case WM_IME_COMPOSITION:
      ime_composition(w, lp);
      return 0;  // DefWindowProc would send the result again as WM_IME_CHAR and WM_CHAR
    case WM_IME_ENDCOMPOSITION:
      if (w->ime_session == NativeImeSession::Active) w->ime_session = NativeImeSession::Idle;
      ime_end(w);
      return 0;
    case WM_IME_REQUEST:
      if (wp == IMR_QUERYCHARPOSITION) return ime_char_position(w, (IMECHARPOSITION*)lp);
      break;
    case WM_INPUTLANGCHANGE:  // another input method (rare): it gets the caret at once
      w->ime_placed = false;
      ime_caret(w);
      ime_place(w);
      break;
    case WM_SETTINGCHANGE:  // "ImmersiveColorSet" (dark or light, the accent), SPI_SETHIGHCONTRAST, SPI_SETCLIENTAREAANIMATION...
    case WM_SYSCOLORCHANGE:
    case WM_DWMCOLORIZATIONCOLORCHANGED:
    case WM_THEMECHANGED:
      theme_changed();  // a read (microseconds): an event only when something changed
      break;
    case WM_GETOBJECT:
      if (w->access && !w->dead) {
        isize r = 0;
        if (w->access((usize)wp, (isize)lp, &r)) return (LRESULT)r;
      }
      break;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

static void show_panic(const char* msg) { MessageBoxA(nullptr, msg, "inkwell: fatal error", MB_OK | MB_ICONERROR | MB_TASKMODAL); }

bool init() {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  g.instance = GetModuleHandleW(nullptr);
  STARTUPINFOW si = {};
  si.cb = sizeof si;
  GetStartupInfoW(&si);
  g.show_cmd = (si.dwFlags & STARTF_USESHOWWINDOW) ? si.wShowWindow : SW_SHOWNORMAL;
  g.wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  if (!g.wake) return false;
  if (!has_panic_hook()) set_panic_hook(show_panic);  // keep a host's hook (the test runner prints instead of a modal box)
  build_keymap();
  static const LPCWSTR ids[(int)Cursor::Count] = {IDC_ARROW,  IDC_IBEAM,    IDC_HAND,    IDC_CROSS, IDC_SIZEWE, IDC_SIZENS,
                                                  IDC_SIZENWSE, IDC_SIZENESW, IDC_SIZEALL, IDC_NO,    IDC_WAIT,   nullptr};
  for (int i = 0; i < (int)Cursor::Count; i++) g.cursors[i] = ids[i] ? LoadCursorW(nullptr, ids[i]) : nullptr;

  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof wc;
  wc.style = CS_OWNDC;  // one persistent DC per window (required by WGL)
  wc.lpfnWndProc = wndproc;
  wc.hInstance = g.instance;
  HICON app_icon = (HICON)LoadImageW(g.instance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                     GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON),
                                     LR_DEFAULTCOLOR | LR_SHARED);
  HICON app_icon_sm = (HICON)LoadImageW(g.instance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                        LR_DEFAULTCOLOR | LR_SHARED);
  wc.hIcon = app_icon ? app_icon : LoadIconW(nullptr, IDI_APPLICATION);
  wc.hIconSm = app_icon_sm ? app_icon_sm : wc.hIcon;
  wc.lpszClassName = kClassName;
  if (!RegisterClassExW(&wc)) return false;
  util::record_loop_owner();
  return true;
}

Window* window_create(const WindowDesc& d, App* app) {
  Window* w = heap_new<Window>();
  w->ime_sequence = next_ime_id();
  w->app = app;
  w->min_size = {d.min_width, d.min_height};
  // A frame from window_placement goes back where it was, if a monitor still shows it.
  RECT saved = {d.placement.x0, d.placement.y0, d.placement.x1, d.placement.y1};
  bool placed = !d.placement.empty() && MonitorFromRect(&saved, MONITOR_DEFAULTTONULL);
  w->custom = d.title_bar != TitleBar::System;  // Auto: the app's title bar looks native here
  // A maximized launch creates the window maximized (hidden), so window_show can show it with
  // SW_SHOWNA, without activating: SW_SHOWMAXIMIZED activates first, which runs input method setup
  // (about 25 ms) before the first frame is visible. A window maximized last time starts the same
  // way, unless the launcher asked for another show state.
  bool maximized = g.show_cmd == SW_SHOWMAXIMIZED || (d.maximized && placed && g.show_cmd == SW_SHOWNORMAL);
  w->start_maximized = maximized;
  ArenaScope scope(scratch());
  HWND hwnd = CreateWindowExW(kExStyle, kClassName, utf8_to_wide(scratch(), d.title), kStyle | (maximized ? WS_MAXIMIZE : 0),
                              CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, nullptr, nullptr, g.instance, w);
  if (!hwnd) {
    heap_delete(w);
    return nullptr;
  }
  if (placed) {
    // The normal frame (workspace coordinates, as GetWindowPlacement gave them). showCmd SW_HIDE
    // updates the placement only: the window stays hidden (and maximized when it is).
    WINDOWPLACEMENT wp = {};
    wp.length = sizeof wp;
    GetWindowPlacement(hwnd, &wp);
    wp.rcNormalPosition = saved;
    wp.showCmd = SW_HIDE;
    SetWindowPlacement(hwnd, &wp);
  }
  // Size the client area in logical pixels at the DPI of the monitor the window landed on.
  UINT dpi = GetDpiForWindow(hwnd);
  w->scale = (f32)dpi / 96.0f;
  RECT r = {0, 0, (LONG)lroundf((f32)d.width * w->scale), (LONG)lroundf((f32)d.height * w->scale)};
  adjust_rect(w, &r, dpi);
  if (placed) {
    // The saved frame has its size already.
  } else if (maximized) {
    // The size to restore to. showCmd SW_HIDE updates the placement only: the window stays hidden
    // and maximized.
    WINDOWPLACEMENT wp = {};
    wp.length = sizeof wp;
    GetWindowPlacement(hwnd, &wp);
    wp.rcNormalPosition.right = wp.rcNormalPosition.left + (r.right - r.left);
    wp.rcNormalPosition.bottom = wp.rcNormalPosition.top + (r.bottom - r.top);
    wp.showCmd = SW_HIDE;
    SetWindowPlacement(hwnd, &wp);
  } else {
    SetWindowPos(hwnd, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
  }
  RECT cr;
  GetClientRect(hwnd, &cr);
  w->size_px = {cr.right - cr.left, cr.bottom - cr.top};
  w->maximized = IsZoomed(hwnd) != 0;
  w->frame = compute_frame(w);
  w->next = g.windows;
  g.windows = w;
  return w;
}

void window_destroy(Window* w) {
  if (w->dead) return;
  window_track_occlusion(w, false);  // the hooks go with the last tracking window
  w->dead = true;
  if (w->hwnd) DestroyWindow(w->hwnd);
}

void window_show(Window* w, ShowTiming* timing) {
  if (w->dead) return;
  SweepGuard sweep_guard;
  ShowTiming t;
  int cmd = g.show_cmd;
  bool first_show = !w->shown;
  auto disable_before_activation = [&] {
    if (first_show && !w->ime_enabled && w->ime_associated) ime_sync(w, true);
  };
  w->shown = true;  // before ShowWindow, so its synchronous FocusIn and Resize reach the app
  if (w->drop_wanted && !w->drop) {
    // OLE initialization costs milliseconds: after the first frame is on screen, not before.
    HWND hwnd = w->hwnd;
    post([hwnd] {
      if (Window* x = window_of(hwnd)) drop_register(x);
    });
  }
  if (cmd == SW_MINIMIZE || cmd == SW_SHOWMINIMIZED || cmd == SW_SHOWMINNOACTIVE || cmd == SW_FORCEMINIMIZE) {
    disable_before_activation();  // restore may activate before any frame has run
    ShowWindow(w->hwnd, cmd);  // the first frame comes with the restore
    w->appeared = true;
    if (timing) *timing = t;
    return;
  }
  // SW_HIDE is ignored: an editor started invisible could never be shown.
  bool activate = cmd != SW_SHOWNOACTIVATE && cmd != SW_SHOWNA;
  // Cloaked while showing, so the window appears with its first frame instead of a blank client area.
  BOOL cloak = TRUE;
  DwmSetWindowAttribute(w->hwnd, DWMWA_CLOAK, &cloak, sizeof cloak);
  u64 frames = w->counts.frames;
  // Neither command activates. A maximized launch's window was created maximized: SW_SHOWNA shows
  // it in that state. SW_SHOWNOACTIVATE also keeps Windows from substituting STARTUPINFO's show
  // command (it does that for a first SW_SHOWNORMAL).
  ShowWindow(w->hwnd, cmd == SW_SHOWMAXIMIZED || w->start_maximized ? SW_SHOWNA : SW_SHOWNOACTIVATE);
  if (w->counts.frames == frames) frame(w);  // ShowWindow may render already, when it resizes
  ValidateRect(w->hwnd, nullptr);
  cloak = FALSE;
  DwmSetWindowAttribute(w->hwnd, DWMWA_CLOAK, &cloak, sizeof cloak);
  w->appeared = true;
  t.shown = time_ns();
  if (w->track_occlusion) set_visible(w, window_shows(w));  // the first frame ran cloaked
  // DWM composes the uncloaked window on its own; activating meanwhile does not delay it.
  disable_before_activation();  // even a non-activating show can be foregrounded before idle
  if (activate) {
    SetForegroundWindow(w->hwnd);
    t.activated = time_ns();
  }
  if (timing) *timing = t;
}

void window_request_frame(Window* w) { w->requests.requested = true; }

void window_request_frame_at(Window* w, u64 t) {
  if (!w->requests.content_at || t < w->requests.content_at) w->requests.content_at = t;
}

u64* util::runtime_wake_slot(Window* w) { return &w->requests.runtime_at; }
void util::posted_wake() { SetEvent(g.wake); }

void window_request_wake_at(Window* w, u64 t) {
  if (!w->requests.wake_at || t < w->requests.wake_at) w->requests.wake_at = t;
}

bool window_visible(Window* w) { return w->visible; }

void window_track_occlusion(Window* w, bool on) {
  if (w->dead || w->track_occlusion == on) return;
  occlusion_track(w, on);
  // Known at once: the caller reads window_visible next, without an event.
  w->visible = !w->minimized && (!on || window_shows(w));
  occlusion_follow_moves();
}

V2i window_size_px(Window* w) { return w->size_px; }

bool window_placement(Window* w, RectI* frame, bool* maximized) {
  WINDOWPLACEMENT wp = {};
  wp.length = sizeof wp;
  if (w->dead || !GetWindowPlacement(w->hwnd, &wp)) return false;
  const RECT& r = wp.rcNormalPosition;
  *frame = {r.left, r.top, r.right, r.bottom};
  *maximized = wp.showCmd == SW_SHOWMAXIMIZED || IsZoomed(w->hwnd);
  return true;
}
f32 window_scale(Window* w) { return w->scale; }

void window_set_cursor(Window* w, Cursor c) {
  if (w->cursor == c) return;
  w->cursor = c;
  if (w->mouse_inside) SetCursor(c == Cursor::Hidden ? nullptr : g.cursors[(int)c]);
}

void window_set_title(Window* w, Str title) {
  if (w->dead) return;
  ArenaScope scope(scratch());
  SetWindowTextW(w->hwnd, utf8_to_wide(scratch(), title));
}

void* window_native(Window* w) { return w->hwnd; }

void window_set_access_handler(Window* w, Fn<bool(usize wparam, isize lparam, isize* result)> handler) { w->access = handler; }
void window_set_hit_regions(Window* w, Slice<const HitRegion> regions) {
  if (w->dead) return;
  w->regions.clear();
  w->regions.append(regions.data, (u32)regions.len);
}

WindowFrame window_frame(Window* w) {
  // Before show, notifications do not reach the app and caption messages need not match
  // thread activation. Sample at the host's read, not only at window creation.
  if (!w->shown) {
    bool active = GetActiveWindow() == w->hwnd;
    if (w->active != active) {
      w->active = active;
      w->frame = compute_frame(w);
    }
  }
  return w->frame;
}

// Posted commands: DefWindowProc acts on them once the caller's handler returned.
void window_minimize(Window* w) {
  if (!w->dead) PostMessageW(w->hwnd, WM_SYSCOMMAND, SC_MINIMIZE, 0);
}

void window_maximize(Window* w) {
  if (!w->dead && !IsZoomed(w->hwnd)) PostMessageW(w->hwnd, WM_SYSCOMMAND, SC_MAXIMIZE, 0);
}

void window_restore(Window* w) {
  if (!w->dead && (IsZoomed(w->hwnd) || IsIconic(w->hwnd))) PostMessageW(w->hwnd, WM_SYSCOMMAND, SC_RESTORE, 0);
}

void window_request_close(Window* w) {
  if (!w->dead) PostMessageW(w->hwnd, WM_SYSCOMMAND, SC_CLOSE, 0);
}

void window_set_fullscreen(Window* w, bool on) {
  if (w->dead) return;
  HWND hwnd = w->hwnd;
  post([hwnd, on] {
    if (Window* x = window_of(hwnd)) apply_fullscreen(x, on);
  });
}

void window_show_system_menu(Window* w, V2 p) {
  if (w->dead) return;
  HWND hwnd = w->hwnd;
  POINT pt = {(LONG)lroundf(p.x * w->scale), (LONG)lroundf(p.y * w->scale)};
  ClientToScreen(hwnd, &pt);
  post([hwnd, pt] {  // the menu's modal loop runs after the handler returned
    if (window_of(hwnd)) system_menu(hwnd, pt);
  });
}

static void apply_title_bar(Window* w, bool custom) {
  if (w->dead || custom == w->custom) return;
  w->custom = custom;
  w->nc_hover = false;
  // The window keeps its rect: WM_NCCALCSIZE gives the client area the title bar or takes it.
  SetWindowPos(w->hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
  if (!w->dead) update_frame(w);
}

// A task: SWP_FRAMECHANGED sends WM_SIZE at once, whose Resize event and frame would run inside
// the event handler that switched (a title bar switch removing the switch's own elements).
void window_set_title_bar(Window* w, TitleBar t) {
  if (w->dead) return;
  HWND hwnd = w->hwnd;
  bool custom = t != TitleBar::System;
  post([hwnd, custom] {
    if (Window* x = window_of(hwnd)) apply_title_bar(x, custom);
  });
}

void quit(i32 code) {
  g.quit = true;
  g.exit_code = code;
}

void post(Fn<void()> task) {
  AcquireSRWLockExclusive(&g.post_lock);
  g.posted.push(task);
  ReleaseSRWLockExclusive(&g.post_lock);
  SetEvent(g.wake);
}

// Tasks run outside the lock, so a task may post more (they run on the next pass). A task that
// pumps messages does not run tasks recursively, and neither does a modal loop inside a frame (they
// run once its PostedHold goes).
static void run_posted() {
  static bool active = false;
  if (active) return;
  if (util::posted_holds) {
    util::posted_deferred = true;
    return;
  }
  active = true;
  AcquireSRWLockExclusive(&g.post_lock);
  swap(g.posted, g.running);
  ReleaseSRWLockExclusive(&g.post_lock);
  for (Fn<void()>& task : g.running) task();
  g.running.clear();
  active = false;
}

static void sweep_dead_windows() {
  if (g.sweep_hold) return;
  Window** link = &g.windows;
  while (*link) {
    Window* w = *link;
    if (w->dead) {
      *link = w->next;
      if (w->track_occlusion) occlusion_track(w, false);  // destroyed by the OS
      heap_delete(w);
    } else {
      link = &w->next;
    }
  }
}

// The next message, if any. Input methods take keys as they are read: their state is the app's first.
static bool read_message(MSG* msg) {
  UINT flags = ime_before_read();
  return PeekMessageW(msg, nullptr, 0, 0, flags);
}

// A frame is requested or due soon (an animation runs; a caret blink's next one is far).
static bool frames_pending(u64 now) {
  for (Window* w = g.windows; w; w = w->next)
    if (!w->minimized && w->shown && w->requests.due(now + 49'999'999)) return true;
  return false;
}

// After the loop's frames: what windows that ran no frame changed; input methods switch once no
// frame is pending (an animation runs on) or the wait is over.
static void ime_after_frames() {
  if (!g.ime_dirty) return;
  u64 now = time_ns();
  ime_sync_all(!frames_pending(now) || ime_switch_due(now));
}

// How long the message loop sleeps (ms) when no message arrives: until the earliest timed frame is
// due or input methods must switch; INFINITE with neither (occlusion follows events, never a timer).
static DWORD loop_timeout(u64 now) {
  DWORD timeout = INFINITE;
  for (Window* w = g.windows; w; w = w->next) {
    if (w->minimized || !w->shown) continue;
    if (w->requests.requested) return 0;
    if (u64 at = w->requests.next_at()) {
      u64 ms = at <= now ? 0 : (at - now + 999999) / 1000000;
      timeout = min<DWORD>(timeout, (DWORD)min<u64>(ms, 0x7FFFFFFF));
    }
  }
  if (g.ime_switch_at && timeout) {
    u64 ms = g.ime_switch_at <= now ? 0 : (g.ime_switch_at - now + 999999) / 1000000;
    timeout = min<DWORD>(timeout, (DWORD)min<u64>(ms, 0x7FFFFFFF));
  }
  return timeout;
}

static i32 run_loop() {
  for (;;) {
    MSG msg;
    while (read_message(&msg)) {
      if (msg.message == WM_QUIT) return (i32)msg.wParam;
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    run_posted();
    sweep_dead_windows();
    if (g.quit) return g.exit_code;
    if (!g.windows) return 0;
    occlusion_update();  // before the frames: a window covered since needs none

    u64 now = time_ns();
    for (Window* w = g.windows; w; w = w->next)
      if (w->requests.due(now)) frame(w, now);
    ime_after_frames();
    sweep_dead_windows();
    if (g.quit) return g.exit_code;

    DWORD timeout = loop_timeout(time_ns());
    if (timeout) {
      DWORD woke = MsgWaitForMultipleObjectsEx(1, &g.wake, timeout, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
      g.loop_wakes++;
      g.loop_timeouts += woke == WAIT_TIMEOUT;
    }
  }
}

i32 run() {
  i32 code = run_loop();
  shutdown();
  return code;
}

bool pump() {
  MSG msg;
  while (!g.quit && read_message(&msg)) {
    if (msg.message == WM_QUIT) {
      quit((i32)msg.wParam);
      break;
    }
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  if (!g.quit) run_posted();
  sweep_dead_windows();
  if (!g.quit) occlusion_update();
  // A loop of the app's own runs its frames itself (they are behind it) and is never idle: input
  // methods switch before a key or once the wait is over.
  ime_sync_all(ime_switch_due(time_ns()));
  sweep_dead_windows();
  return !g.quit;
}

// Nothing to hand over: the clipboard keeps what SetClipboardData gave it after the app exits.
void shutdown() {}

u64 process_start_time_ns() {
  FILETIME created, exited, kernel, user, now;
  if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) return time_ns();
  GetSystemTimePreciseAsFileTime(&now);
  u64 t = time_ns();
  u64 c = ((u64)created.dwHighDateTime << 32) | created.dwLowDateTime;
  u64 n = ((u64)now.dwHighDateTime << 32) | now.dwLowDateTime;
  u64 ago = n > c ? (n - c) * 100 : 0;  // FILETIME ticks are 100 ns
  return t > ago ? t - ago : 0;
}

MemoryUsage detail::read_memory_usage(PrivateMemoryFields* fields) {
  if (fields) *fields = {};
  // PROCESS_MEMORY_COUNTERS_EX2 (PrivateWorkingSetSize) needs Windows 10 21H2 or later.
  PROCESS_MEMORY_COUNTERS_EX2 pmc = {};
  pmc.cb = sizeof pmc;
  bool ex2 = K32GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pmc, sizeof pmc) != 0;
  if (!ex2) {
    pmc = {};
    pmc.cb = sizeof(PROCESS_MEMORY_COUNTERS_EX);
    if (!K32GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pmc, pmc.cb)) return {};
  }
  if (fields) *fields = PrivateMemoryFields::windows(ex2 && pmc.cb >= sizeof pmc);
  return {.private_bytes = pmc.PrivateUsage,
          .private_working_set = pmc.PrivateWorkingSetSize,
          .working_set = pmc.WorkingSetSize,
          .peak_working_set = pmc.PeakWorkingSetSize};
}

MemoryUsage memory_usage() { return detail::read_memory_usage(nullptr); }

// ---------------------------------------------------------------------------------------------
// Clipboard

// The clipboard's owner: a message-only window, created on first use.
static HWND clipboard_window() {
  if (g.clip_hwnd) return g.clip_hwnd;
  HINSTANCE inst = GetModuleHandleW(nullptr);
  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof wc;
  wc.lpfnWndProc = DefWindowProcW;
  wc.hInstance = inst;
  wc.lpszClassName = L"iw.clipboard";
  RegisterClassExW(&wc);  // fails harmlessly when registered already
  g.clip_hwnd = CreateWindowExW(0, L"iw.clipboard", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, nullptr);
  return g.clip_hwnd;
}

// Another app may hold the clipboard open for a moment.
static bool open_clipboard(int tries = 20) {
  HWND owner = clipboard_window();
  for (int i = 0; i < tries; i++) {
    if (OpenClipboard(owner)) return true;
    Sleep(5);
  }
  return false;
}

static bool set_global(UINT cf, const void* data, usize n, usize zeros) {
  usize total = n + zeros;
  if (!total || total < n) return false;
  HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, total);
  if (!h) return false;
  u8* p = (u8*)GlobalLock(h);
  if (!p) {
    GlobalFree(h);
    return false;
  }
  if (n) memcpy(p, data, n);
  if (zeros) memset(p + n, 0, zeros);
  GlobalUnlock(h);
  if (SetClipboardData(cf, h)) return true;
  GlobalFree(h);
  return false;
}

// Keeps the clipboard's contents out of clipboard history, cloud clipboard and monitors.
static void set_excluded() {
  DWORD zero = 0;
  set_global(g.cf.exclude, &zero, sizeof zero, 0);
  set_global(g.cf.history, &zero, sizeof zero, 0);
  set_global(g.cf.cloud, &zero, sizeof zero, 0);
}

bool clipboard_write(const TransferData& d, Selection s) {
  if (s != Selection::Clipboard) return false;
  ArenaScope scope(scratch());
  Array<ClipFormat> formats;
  bool ok = encode_formats(d, scratch(), true, &formats);
  if (!open_clipboard()) return false;
  EmptyClipboard();
  for (const ClipFormat& f : formats) ok &= set_global(f.cf, f.bytes.data, f.bytes.len, 0);
  if (d.sensitive || g.test_clipboard) set_excluded();
  CloseClipboard();
  return ok;
}

bool clipboard_read(Arena& a, TransferData* out, u8 formats, Slice<const Str> custom, Selection s) {
  *out = {};
  if (s != Selection::Clipboard || !open_clipboard()) return false;
  ClipboardSource src;
  bool ok = read_formats(src, a, out, formats, custom);
  CloseClipboard();
  return ok;
}

u8 clipboard_formats(Selection s) {
  if (s != Selection::Clipboard) return 0;
  ClipboardSource src;
  return source_formats(src);
}

bool clipboard_has(Str type, Selection s) {
  if (s != Selection::Clipboard) return false;
  UINT cf = custom_format(type);
  return cf && IsClipboardFormatAvailable(cf);
}

u64 clipboard_change_count() { return GetClipboardSequenceNumber(); }

void clipboard_cut_pasted(u64 change_count) {
  if ((u64)GetClipboardSequenceNumber() != change_count) return;  // something else was copied since
  register_formats();
  // The shell's delete-on-paste protocol: Paste Succeeded alone tells the source (Explorer) that
  // the target moved the files itself, so it stops showing them cut and deletes nothing.
  IDataObject* obj = nullptr;
  if (ole_init() && SUCCEEDED(g.ole.OleGetClipboard(&obj)) && obj) {
    set_effect_data(obj, g.cf.pasted, DROPEFFECT_MOVE);
    obj->Release();
  }
  // Its paths are gone: empty it (unless it changed after all, while the source heard of it).
  if (open_clipboard()) {
    if ((u64)GetClipboardSequenceNumber() == change_count) EmptyClipboard();
    CloseClipboard();
  }
}

// ---------------------------------------------------------------------------------------------
// File dialogs: IFileOpenDialog and IFileSaveDialog on a thread of their own (a COM apartment of
// its own too). Show runs a modal loop there, so the app's loop keeps going; the owner window is
// disabled meanwhile, as for any modal dialog.

struct DialogJob {
  FileDialogKind kind = FileDialogKind::Open;
  bool multiple = false;
  HWND parent = nullptr;
  Arena arena;  // the job's strings, written by the dialog thread while it runs
  wchar_t* title = nullptr;
  wchar_t* folder = nullptr;
  wchar_t* name = nullptr;
  wchar_t* ext = nullptr;
  COMDLG_FILTERSPEC* specs = nullptr;
  u32 nspecs = 0;
  Fn<void(const FileDialogResult&)> done;
  Thread* thread = nullptr;
  Array<Str> paths;
  i32 filter = -1;
  String error;
};

static wchar_t* job_wide(DialogJob* job, Str s, bool backslashes) {
  if (!s.len()) return nullptr;
  wchar_t* w = utf8_to_wide(job->arena, s);
  if (backslashes)
    for (wchar_t* p = w; *p; p++)
      if (*p == L'/') *p = L'\\';
  return w;
}

static void dialog_finish(DialogJob* job) {
  if (job->thread) thread_join(job->thread);
  FileDialogResult r;
  r.paths = {job->paths.data, job->paths.len};
  r.filter = job->filter;
  r.error = job->error.str();
  if (job->done) job->done(r);
  arena_destroy(job->arena);
  heap_delete(job);
}

static void dialog_add(DialogJob* job, IShellItem* item) {
  PWSTR p = nullptr;
  if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &p)) || !p) return;
  job->paths.push(util::utf16_to_utf8(job->arena, (const u16*)p, wcslen(p)));
  g.ole.CoTaskMemFree(p);
}

static void dialog_run(DialogJob* job) {
  HRESULT hr = g.ole.CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  bool com = SUCCEEDED(hr);
  IFileDialog* dlg = nullptr;
  if (com) {
    CLSID clsid = job->kind == FileDialogKind::Save ? __uuidof(FileSaveDialog) : __uuidof(FileOpenDialog);
    hr = g.ole.CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IFileDialog), (void**)&dlg);
  }
  if (SUCCEEDED(hr) && dlg) {
    FILEOPENDIALOGOPTIONS o = 0;
    dlg->GetOptions(&o);
    o |= FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | FOS_PATHMUSTEXIST;
    if (job->kind == FileDialogKind::Open) o |= FOS_FILEMUSTEXIST | (job->multiple ? FOS_ALLOWMULTISELECT : 0);
    else if (job->kind == FileDialogKind::Save) o |= FOS_OVERWRITEPROMPT;
    else o |= FOS_PICKFOLDERS;
    dlg->SetOptions(o);
    if (job->title) dlg->SetTitle(job->title);
    if (job->nspecs) {
      dlg->SetFileTypes(job->nspecs, job->specs);
      dlg->SetFileTypeIndex(1);
    }
    if (job->ext) dlg->SetDefaultExtension(job->ext);
    if (job->folder) {
      IShellItem* item = nullptr;
      if (SUCCEEDED(g.shell.SHCreateItemFromParsingName(job->folder, nullptr, __uuidof(IShellItem), (void**)&item))) {
        dlg->SetFolder(item);
        item->Release();
      }
    }
    if (job->name) dlg->SetFileName(job->name);
    hr = dlg->Show(job->parent);
    if (SUCCEEDED(hr)) {
      IFileOpenDialog* open = nullptr;
      IShellItemArray* items = nullptr;
      if (job->kind == FileDialogKind::Open && SUCCEEDED(dlg->QueryInterface(__uuidof(IFileOpenDialog), (void**)&open)) &&
          SUCCEEDED(open->GetResults(&items))) {
        DWORD n = 0;
        items->GetCount(&n);
        for (DWORD i = 0; i < n; i++) {
          IShellItem* it = nullptr;
          if (FAILED(items->GetItemAt(i, &it))) continue;
          dialog_add(job, it);
          it->Release();
        }
      } else {
        IShellItem* it = nullptr;
        if (SUCCEEDED(dlg->GetResult(&it))) {
          dialog_add(job, it);
          it->Release();
        }
      }
      if (items) items->Release();
      if (open) open->Release();
      UINT index = 0;
      if (job->nspecs && SUCCEEDED(dlg->GetFileTypeIndex(&index)) && index >= 1) job->filter = (i32)index - 1;
    } else if (hr != HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
      job->error.appendf("the file dialog failed (0x%08lx)", (unsigned long)hr);
    }
    dlg->Release();
  } else {
    job->error.appendf("no file dialog (0x%08lx)", (unsigned long)hr);
  }
  if (com) g.ole.CoUninitialize();
  post([job] { dialog_finish(job); });
}

void file_dialog(const FileDialogDesc& d, Fn<void(const FileDialogResult&)> done) {
  DialogJob* job = heap_new<DialogJob>();
  arena_init(job->arena, 1 << 20);
  job->done = done;
  if (!load_ole() || !load_shell()) {
    job->error.append("COM is not available");
    post([job] { dialog_finish(job); });
    return;
  }
  job->kind = d.kind;
  job->multiple = d.multiple;
  job->parent = d.parent && !d.parent->dead ? d.parent->hwnd : nullptr;
  job->title = job_wide(job, d.title, false);
  job->folder = job_wide(job, d.folder, true);
  job->name = job_wide(job, d.name, false);
  if (d.kind != FileDialogKind::Folder && d.filters.len) {
    job->specs = arena_array<COMDLG_FILTERSPEC>(job->arena, d.filters.len);
    for (const FileFilter& f : d.filters) {
      // The dialog wants "*.md;*.markdown".
      String spec;
      for (Str p : util::filter_patterns(job->arena, f.patterns)) {
        if (spec.len()) spec.append(';');
        spec.append(p);
      }
      const wchar_t* name = f.name.len() ? job_wide(job, f.name, false) : L"";
      job->specs[job->nspecs++] = {name, job_wide(job, spec.len() ? spec.str() : Str("*"), false)};
    }
    // Save: a name typed without an extension gets the selected filter's (the dialog follows the
    // selection once a default extension is set).
    Slice<const Str> first = util::filter_patterns(job->arena, d.filters[0].patterns);
    Str ext = first.len ? util::pattern_extension(first[0]) : Str();
    if (d.kind == FileDialogKind::Save && ext.len()) job->ext = job_wide(job, ext, false);
  }
  job->thread = thread_start([job] { dialog_run(job); }, "file dialog");
}

// ---------------------------------------------------------------------------------------------
// Shell

// Runs a shell call on a thread of its own (COM initialized there): ShellExecute and the Explorer
// window can take a while to start.
struct ShellJob {
  Thread* thread = nullptr;
  wchar_t* target = nullptr;
  bool reveal = false;
};

static void shell_run(ShellJob* job) {
  HRESULT co = g.ole.CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  if (job->reveal) {
    HRESULT hr = E_FAIL;
    if (PIDLIST_ABSOLUTE pidl = g.shell.ILCreateFromPathW(job->target)) {
      hr = g.shell.SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
      g.shell.ILFree(pidl);
    }
    if (FAILED(hr)) log_info("platform: cannot show the file in Explorer (0x%08lx)", (unsigned long)hr);
  } else {
    INT_PTR r = (INT_PTR)g.shell.ShellExecuteW(nullptr, L"open", job->target, nullptr, nullptr, SW_SHOWNORMAL);
    if (r <= 32) log_info("platform: cannot open the URL (ShellExecute error %d)", (int)r);
  }
  if (SUCCEEDED(co)) g.ole.CoUninitialize();
  post([job] {
    thread_join(job->thread);
    heap_free(job->target);
    heap_delete(job);
  });
}

static bool shell_start(Str target, bool reveal) {
  if (!target.len() || !load_ole() || !load_shell()) return false;
  ShellJob* job = heap_new<ShellJob>();
  job->target = heap_wide(target);
  job->reveal = reveal;
  if (reveal)
    for (wchar_t* p = job->target; *p; p++)
      if (*p == L'/') *p = L'\\';
  job->thread = thread_start([job] { shell_run(job); }, reveal ? "reveal path" : "open url");
  return true;
}

bool open_url(Str url) { return util::has_url_scheme(url) && shell_start(url, false); }

bool reveal_path(Str path) { return shell_start(path, true); }

static Str env_folder(Arena& a, const wchar_t* name) {
  wchar_t buf[MAX_PATH * 2];
  DWORD n = GetEnvironmentVariableW(name, buf, (DWORD)IW_COUNT(buf));
  if (!n || n >= IW_COUNT(buf)) return {};
  while (n > 3 && buf[n - 1] == L'\\') n--;
  return util::utf16_to_utf8(a, (const u16*)buf, n);
}

static Str shell_folder(Arena& a, REFKNOWNFOLDERID id) {
  if (!load_shell() || !load_ole()) return {};
  PWSTR p = nullptr;
  Str r;
  if (SUCCEEDED(g.shell.SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &p)) && p)
    r = util::utf16_to_utf8(a, (const u16*)p, wcslen(p));
  if (p) g.ole.CoTaskMemFree(p);
  return r;
}

Str known_folder(Arena& a, Folder f) {
  Str r;
  switch (f) {
    case Folder::Home:
      r = env_folder(a, L"USERPROFILE");
      if (!r.len()) r = shell_folder(a, FOLDERID_Profile);
      return r;
    case Folder::Documents: return shell_folder(a, FOLDERID_Documents);
    case Folder::Desktop: return shell_folder(a, FOLDERID_Desktop);
    case Folder::Downloads: return shell_folder(a, FOLDERID_Downloads);
    case Folder::Config:
      r = env_folder(a, L"APPDATA");
      if (!r.len()) r = shell_folder(a, FOLDERID_RoamingAppData);
      return r;
    case Folder::Data:
    case Folder::Cache:
      r = env_folder(a, L"LOCALAPPDATA");
      if (!r.len()) r = shell_folder(a, FOLDERID_LocalAppData);
      return r;
    case Folder::Temp: {
      wchar_t buf[MAX_PATH + 2];
      DWORD n = GetTempPathW((DWORD)IW_COUNT(buf), buf);
      if (!n || n >= IW_COUNT(buf)) return {};
      while (n > 3 && buf[n - 1] == L'\\') n--;
      return util::utf16_to_utf8(a, (const u16*)buf, n);
    }
  }
  return {};
}

// ---------------------------------------------------------------------------------------------
// Tests

// The clipboard's contents in memory: the formats held in global memory (nearly all), and an
// enhanced metafile as its bits. Formats Windows synthesizes from these (CF_TEXT from
// CF_UNICODETEXT, CF_BITMAP from CF_DIB, CF_METAFILEPICT from CF_ENHMETAFILE) come back with them.
struct ClipSnapshot {
  Array<UINT> formats;
  Array<Array<u8>> data;
};

static bool global_format(UINT f) {
  switch (f) {
    case CF_BITMAP:
    case CF_METAFILEPICT:
    case CF_PALETTE:
    case CF_ENHMETAFILE:
    case CF_OWNERDISPLAY:
    case CF_DSPBITMAP:
    case CF_DSPMETAFILEPICT:
    case CF_DSPENHMETAFILE:
      return false;
  }
  return !(f >= CF_PRIVATEFIRST && f <= CF_PRIVATELAST) && !(f >= CF_GDIOBJFIRST && f <= CF_GDIOBJLAST);
}

// Test processes running at once share the session's clipboard: each holds this lock while its
// clipboard is private, so none overwrites another's test data, or saves it as the user's.
static const wchar_t kTestClipboardLock[] = L"Local\\inkwell-test-clipboard";
constexpr DWORD kTestClipboardWaitMs = 60000;
constexpr int kTestClipboardTries = 400;       // 2 s for another app to close the clipboard
constexpr int kTestClipboardLongTries = 2000;  // 10 s, before putting the user's contents back is left for later

static bool clip_save(ClipSnapshot* s) {
  if (!open_clipboard(kTestClipboardTries)) {
    log_info("platform: another app kept the clipboard open: cannot save it");
    return false;
  }
  u32 wanted = 0;
  for (UINT f = EnumClipboardFormats(0); f; f = EnumClipboardFormats(f)) {
    if (f != CF_ENHMETAFILE && !global_format(f)) continue;
    wanted++;
    HANDLE h = GetClipboardData(f);
    if (!h) continue;
    Array<u8> bytes;
    if (f == CF_ENHMETAFILE) {
      UINT n = GetEnhMetaFileBits((HENHMETAFILE)h, 0, nullptr);
      bytes.resize(n);
      if (!n || GetEnhMetaFileBits((HENHMETAFILE)h, n, bytes.data) != n) continue;
    } else {
      const u8* p = (const u8*)GlobalLock((HGLOBAL)h);
      if (!p) continue;
      bytes.append(p, (u32)GlobalSize((HGLOBAL)h));
      GlobalUnlock((HGLOBAL)h);
    }
    s->formats.push(f);
    s->data.push(move(bytes));
  }
  CloseClipboard();
  // Contents its owner does not render now: an empty snapshot would empty the clipboard later.
  if (wanted && !s->formats.len) {
    log_info("platform: the clipboard's contents cannot be read now: not saved");
    return false;
  }
  return true;
}

static bool clip_restore(const ClipSnapshot& s, int tries) {
  if (!open_clipboard(g.test_clip_tries ? g.test_clip_tries : tries)) return false;
  EmptyClipboard();
  for (u32 i = 0; i < s.formats.len; i++) {
    const Array<u8>& b = s.data[i];
    if (s.formats[i] == CF_ENHMETAFILE) {
      HENHMETAFILE h = SetEnhMetaFileBits(b.len, b.data);
      if (h && !SetClipboardData(CF_ENHMETAFILE, h)) DeleteEnhMetaFile(h);
    } else {
      set_global(s.formats[i], b.data, b.len, 0);
    }
  }
  if (s.formats.len) set_excluded();  // the restored contents are not a new clipboard history entry
  CloseClipboard();
  return true;
}

// Puts the saved contents back and lets the lock go. False while another app keeps the clipboard
// open: both are kept then, since another test process would save the test's data as the user's.
static bool clip_put_back(int tries) {
  if (!clip_restore(*g.clip_saved, tries)) return false;
  heap_delete(g.clip_saved);
  g.clip_saved = nullptr;
  ReleaseMutex(g.clip_lock);
  CloseHandle(g.clip_lock);
  g.clip_lock = nullptr;
  return true;
}

static void clip_put_back_at_exit() {
  if (g.clip_saved && !clip_put_back(kTestClipboardLongTries))
    log_info("platform: another app kept the clipboard open to the end: it keeps a test's data");
}

bool util::test_private_clipboard(bool on) {
  register_formats();
  if (!on) {
    if (!g.clip_saved) return true;
    g.test_clipboard = false;
    if (clip_put_back(kTestClipboardTries) || clip_put_back(kTestClipboardLongTries)) return true;
    // Tried again when the next test takes the clipboard, and as the process exits.
    log_info("platform: another app kept the clipboard open: putting it back is left for later");
    static bool at_exit = false;
    if (!at_exit) atexit(clip_put_back_at_exit);
    at_exit = true;
    return false;
  }
  if (g.test_clipboard) return true;
  // Contents an earlier test could not put back come first (its lock is still held): saving over
  // them would lose them.
  if (g.clip_saved && !clip_put_back(kTestClipboardLongTries)) return false;
  HANDLE lock = CreateMutexW(nullptr, FALSE, kTestClipboardLock);
  if (!lock) return false;
  // WAIT_ABANDONED: a test process died holding the lock, which is this one's now all the same.
  DWORD r = WaitForSingleObject(lock, kTestClipboardWaitMs);
  if (r != WAIT_OBJECT_0 && r != WAIT_ABANDONED) {
    log_info("platform: another test process held %ls for %lu s", kTestClipboardLock, kTestClipboardWaitMs / 1000);
    CloseHandle(lock);
    return false;
  }
  ClipSnapshot* s = heap_new<ClipSnapshot>();
  if (!clip_save(s)) {
    heap_delete(s);
    ReleaseMutex(lock);
    CloseHandle(lock);
    return false;
  }
  g.clip_lock = lock;
  g.clip_saved = s;
  g.test_clipboard = true;
  return true;
}

// True while the session's lock screen is up.
static bool session_locked() {
  HMODULE wts = LoadLibraryW(L"wtsapi32.dll");
  if (!wts) return false;
  using Query = BOOL(WINAPI*)(HANDLE, DWORD, WTS_INFO_CLASS, LPWSTR*, DWORD*);
  using Free = void(WINAPI*)(PVOID);
  auto query = (Query)(void*)GetProcAddress(wts, "WTSQuerySessionInformationW");
  auto free_info = (Free)(void*)GetProcAddress(wts, "WTSFreeMemory");
  WTSINFOEXW* info = nullptr;
  DWORD bytes = 0;
  bool locked = false;
  if (query && free_info && query(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION, WTSSessionInfoEx, (LPWSTR*)&info, &bytes)) {
    locked = info->Level == 1 && info->Data.WTSInfoExLevel1.SessionFlags == WTS_SESSIONSTATE_LOCK;
    free_info(info);
  }
  FreeLibrary(wts);
  return locked;
}

// OpenClipboard fails for every app while the session is locked. Another reason for it to fail
// (an app holding the clipboard) is not one to skip for.
bool util::test_clipboard_usable() {
  if (OpenClipboard(clipboard_window())) {
    CloseClipboard();
    return true;
  }
  return !session_locked();
}

}  // namespace iw::platform
