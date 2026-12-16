// X11 platform backend (Linux). Also runs on Wayland sessions through XWayland, and under WSLg.
//
// Event loop: poll() on the X connection, an eventfd that post() writes, the earliest timed frame,
// the system theme's D-Bus connection (the portal's SettingChanged signal), and while a file
// dialog is open the D-Bus connection or the dialog helper's pipe. Key text goes through an X
// input method context (Xutf8LookupString), so compose sequences and input methods work; the
// input method opens on the first focus, not at startup. Windows get the default visual
// (TrueColor), which both the CPU backend (XPutImage) and GLX render to.
//
// Clipboard: the app owns its selections (CLIPBOARD, PRIMARY) through an unmapped helper window
// and answers SelectionRequest (TARGETS, MULTIPLE, TIMESTAMP, INCR for large data). Reading asks
// the owner to convert the selection into a property of an unmapped requestor and waits for the
// answer, at most 1 s per step, serving our own selections meanwhile.
//
// System theme: init() starts a worker that asks the xdg-desktop-portal (its own private session
// bus connection, which the loop takes over for the SettingChanged signal); XSettings changes
// and the desktop's startup settings supply the fallback.
//
// Included last in unity builds: Xlib's macros (None, Bool, Expose, FocusIn...) reach nothing after.
#include "platform/platform.h"
#include "platform/private_memory_fields.h"
#include "platform/native.h"
#include "platform/platform_util.cpp"
#include "platform/xsettings.h"
#include "platform/x11_dbus.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <locale.h>
#include <poll.h>
#include <pthread.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/eventfd.h>
#include <sys/wait.h>
#include <unistd.h>
#include <wchar.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/Xresource.h>
#include <X11/XKBlib.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <X11/extensions/XI.h>
#include <X11/extensions/XI2.h>

extern char** environ;

// X event codes under names that do not collide with ours (EventKind::Expose, MouseButton::None...),
// then the colliding macros go. X's Window and Cursor types are spelled XWindow and XCursor below,
// since iw::platform has its own.
namespace {
enum : int {
  kXKeyPress = KeyPress,
  kXKeyRelease = KeyRelease,
  kXButtonPress = ButtonPress,
  kXButtonRelease = ButtonRelease,
  kXMotionNotify = MotionNotify,
  kXEnterNotify = EnterNotify,
  kXLeaveNotify = LeaveNotify,
  kXFocusIn = FocusIn,
  kXFocusOut = FocusOut,
  kXExpose = Expose,
  kXConfigureNotify = ConfigureNotify,
  kXMapNotify = MapNotify,
  kXUnmapNotify = UnmapNotify,
  kXVisibilityNotify = VisibilityNotify,
  kXDestroyNotify = DestroyNotify,
  kXClientMessage = ClientMessage,
  kXPropertyNotify = PropertyNotify,
  kXSelectionClear = SelectionClear,
  kXSelectionRequest = SelectionRequest,
  kXSelectionNotify = SelectionNotify,
};
using XWindow = ::Window;
using XCursor = ::Cursor;
}  // namespace
#undef None
#undef Expose
#undef FocusIn
#undef FocusOut

namespace iw::platform {

enum class StateAction : u8 { None, Add, Remove };
using MaximizeAction = StateAction;

struct XiContact {
  int source, master, detail;
  PointerInfo pointer;
  V2 pos;
  unsigned buttons;
};

struct XiHover {
  int source = 0;
  int master = 0;
  PointerInfo pointer;
  V2 pos;
};

struct Window {
  struct ClickHistory {
    u8 clicks = 0;
    MouseButton button = MouseButton::None;
    u64 time = 0;
    Time xtime = 0;
    bool has_xtime = false;
    i32 x = 0, y = 0;
    int source = 0;
  };
  struct DragSource {
    int xi_source = 0;         // 0 = mouse, >0 = pen sourceid
    int xi_master = 0;         // 0 = core press, >0 = XI2 master deviceid
    unsigned button_mask = 0;  // physical X button bitmask for buttons 1..3
    MouseButton button = MouseButton::None;
  };
  XWindow xwin = 0;
  App* app = nullptr;
  AccessTitleChanged access_title_changed = nullptr;
  Window* next = nullptr;
  XIC ic = nullptr;
  X11Native native;
  V2i size_px;
  V2i min_size;  // logical pixels
  f32 scale = 1;
  util::FrameRequests requests;
  util::FrameCounts counts;
  bool shown = false;  // events and frames flow only after window_show (the app is ready then)
  bool mapped = false;
  bool maximized = false;
  bool minimized = false;
  bool fullscreen = false;
  bool wm_iconic = false;
  bool net_wm_hidden = false;
  TitleBar title_bar = TitleBar::System;
  TitleBar decoration_target = TitleBar::System;
  bool supports_extents_request = false;
  bool retry_decoration_on_map = false;
  unsigned long extents_since = 0;  // property changes after this hint (not necessarily replies)
  bool extents_on_map = false;
  unsigned long decoration_unmap = 0;
  MaximizeAction maximize_on_show = MaximizeAction::None;
  MaximizeAction maximize_in_flight = MaximizeAction::None;
  unsigned long maximize_serial = 0;
  unsigned long maximize_origin_serial = 0;
  StateAction fullscreen_on_show = StateAction::None;
  StateAction fullscreen_in_flight = StateAction::None;
  unsigned long fullscreen_serial = 0;
  unsigned long fullscreen_origin_serial = 0;
  bool minimize_on_show = false;
  StateAction minimize_in_flight = StateAction::None;
  unsigned long minimize_serial = 0;
  bool obscured = false;  // VisibilityNotify: fully covered (never reported under a compositing manager)
  bool rendering = false;
  bool dead = false;
  bool mouse_inside = false;
  bool focused = false;
  u32 focus_gen = 0;
  u32 map_gen = 0;
  WindowFrame emitted_frame;
  bool emitted_visible = false;
  Cursor cursor = Cursor::Arrow;
  u8 buttons = 0;            // bit (1 << MouseButton) per held button
  u8 xi_buttons = 0;         // subset of buttons pressed through XI2
  int mouse_master[6] = {};  // by (u32)MouseButton: XI2 master deviceid, or 0 for core
  int mouse_source[6] = {};  // by (u32)MouseButton: XI2 slave sourceid, or 0 for core
  ClickHistory click, pointer_click;
  DragSource drag_source;
  V2 mouse;
  u8 keys_down[32] = {};  // by keycode: a KeyPress for a held key is a repeat
  long event_mask = 0;
  bool xi_events = false;
  bool xi_prev_events = false;
  bool xi_prox_selected = false;
  bool xi_select_pending = false;
  unsigned long xi_serial = 0;
  Array<XiContact> contacts;
  Array<XiHover> hover_pens;
  // Input method.
  bool composing = false;
  bool ime_enabled = true;
  bool ime_rect_set = false;
  Rect ime_rect;  // logical px
  util::XimPreedit preedit;
  XICCallback preedit_cb[4] = {};  // start, done, draw, caret: they live as long as the context
  // Drag and drop (XDND target).
  bool drop_enabled = false;
  Array<String> drop_custom;
  DropEffect drop_effect = DropNone;
  XWindow dnd_source = 0;
  u32 dnd_version = 0;
  Array<Atom> dnd_types;
  u8 dnd_formats = 0;
  bool dnd_entered = false;  // DragEnter was emitted (on the first XdndPosition)
  V2i dnd_origin;            // the window's top-left in root coordinates
  i32 dnd_x = -1, dnd_y = -1;
  u8 dnd_mods = 0, dnd_allowed = 0;
  DropEffect dnd_answer = DropNone;
  // The frame's look (window_set_chrome; none until the first call) and WindowDesc::background,
  // which an unset caption shows again.
  WindowChrome chrome;
  bool chrome_set = false;
  Color background;
};

// A selection the app owns: a copy of what it put there.
struct Owned {
  Atom selection = 0;
  Arena arena;
  TransferData data;
  Time time = 0;
  bool owned = false;
  unsigned long generation = 0;  // serial of this copy's SetSelectionOwner, including same-window copies
};

struct SelectionBinding {
  const Owned* slot;
  unsigned long generation;

  bool current(bool still_owner) const {
    return slot && generation && slot->owned && slot->generation == generation && still_owner;
  }

  template<class Writer>
  bool publish(bool still_owner, Writer write) const {
    if (!current(still_owner)) return false;
    write();
    return true;
  }
};

static SelectionBinding bind_selection(const Owned* o, unsigned long request_serial) {
  return {o, o && o->owned && request_serial - o->generation <= (~0ul >> 1) ? o->generation : 0};
}

// A large answer sent in chunks (INCR): the requestor deletes the property for each next chunk.
struct Incr {
  SelectionBinding binding = {};
  XWindow requestor = 0;
  unsigned long generation = 0;
  unsigned long serial = 0;
  Atom property = 0, type = 0;
  Array<u8> bytes;
  usize pos = 0;
  u64 last_ns = 0;
};

struct DialogJob;
struct DBusApi;
struct ThemeQuery;

// A FileManager1.ShowItems call waiting for its answer.
struct Reveal {
  u32 serial = 0;
  String folder;  // opened instead when no file manager takes the call
};

// A conversion request that timed out. Its property stays out of use while the owner may still
// write there: the late answer, then the chunks of an incremental one, each deleted as it comes
// (which asks for the next) until the empty one ends the transfer.
struct Pending {
  XWindow owner = 0;
  Atom selection = 0;
  XWindow requestor = 0;
  bool incr = false;         // an incremental answer is under way
  u64 since = 0;             // the latest sign of it
  unsigned long serial = 0;  // the request from which the owner's window is watched
};

// An owner that let a request time out: not asked again until it shows signs of life (traffic on
// a Pending property), its window goes (its id may be another client's next), or kHungNs pass.
struct Hung {
  XWindow owner = 0;
  Atom selection = 0;
  u64 since = 0;
  unsigned long serial = 0;  // the request from which its window is watched
};

static struct {
  Display* dpy;
  int screen;
  XWindow root;
  Visual* visual;
  int depth;
  XIM im;
  bool im_tried;
  XIMStyle im_style;
  XFontSet fontset;  // for over-the-spot preedit
  GC gc;
  Atom wm_protocols, wm_delete, net_wm_name, utf8_string, net_wm_pid;
  Atom net_wm_state, max_horz, max_vert, wm_state_hidden, wm_state_fullscreen;
  Atom wm_change_state, wm_state, net_active_window, gtk_show_window_menu;
  Atom wm_check, net_supported, move_resize, motif_hints, request_extents, frame_extents;
  f32 scale;  // Xft.dpi / 96
  Window* windows;
  bool quit;
  i32 exit_code;
  int wake_fd;  // eventfd written by post()
  pthread_mutex_t post_lock;
  Array<Fn<void()>> posted;  // guarded by post_lock
  Array<Fn<void()>> running;
  XCursor cursors[(int)Cursor::Count];
  Time last_time;  // timestamp of the latest input event (selection requests need one)
  // Selections.
  XWindow helper;  // unmapped: owns the app's selections and receives conversions
  struct {
    Atom clipboard, targets, multiple, timestamp, incr, atom_pair, save_targets, manager, text, compound_text, text_plain,
        text_plain_utf8, text_html, image_png, image_bmp, uri_list, gnome_files, password_hint, kde_cut,
        property,
        xdnd_aware, xdnd_enter, xdnd_position, xdnd_status, xdnd_leave, xdnd_drop, xdnd_finished, xdnd_selection,
        xdnd_type_list, xdnd_copy, xdnd_move, xdnd_link, xdnd_ask, xdnd_action_list, xdnd_proxy;
  } a;
  Owned owned[3];  // CLIPBOARD, PRIMARY, XdndSelection (or the tests' selections that stand for them)
  Array<Incr*> incr;
  struct Subscription { XWindow window; long baseline; unsigned long serial; };
  Array<Subscription> subscriptions;
  usize chunk;  // largest property written at once
  bool test_clipboard;
  u64 clip_changes;
  int xfixes_event;  // XFixesSelectionNotify event code, 0: not watching
  bool xfixes_tried;
  // Reuse one unmapped requestor for successful reads. Quarantine its window on timeout:
  // destroying a window reclaims all its properties; interned atom names would outlive the app.
  XWindow idle_requestor;
  Array<Pending> pending;
  Array<Hung> hung;
  XWindow watching;  // a hung owner's window whose watch is being set up (a BadWindow: it is gone)
  XWindow reading_owner;
  unsigned long reading_serial;
  bool watch_failed;
  int test_step_ms;                     // tests: a shorter kStepMs
  u32 test_conversions, test_timeouts;  // tests: conversion requests sent, and steps that ran out
  // Tests (util::test_private_clipboard): CLIPBOARD, PRIMARY and XdndSelection become these, named
  // after the helper window, so test processes sharing a display never touch each other's (or the
  // user's) selections.
  Atom test_clipboard_sel, test_primary_sel, test_manager, test_xdnd_sel;
  // File dialogs and D-Bus.
  Array<DialogJob*> dialogs;
  DBusApi* dbus_lib;  // the library's functions, loaded on first use
  bool dbus_lib_tried;
  DBusApi* dbus;  // the same, once connected to the session bus
  u64 dbus_gen = 0;
  bool dbus_tried;
  Array<Reveal> reveals;
  bool (*test_open)(Str target);  // tests: called instead of starting xdg-open
  int (*test_utf8_lookup)(XIC, XKeyPressedEvent*, char*, int, KeySym*, Status*);  // tests: wraps Xutf8LookupString
  bool test_spawn_fail_grand;     // tests: force grandchild fork failure in spawn_detached
  // System theme: the desktop's files and the portal's values (section "System theme" at the end).
  SystemTheme theme;
  bool theme_read;            // first getter or first show established the baseline
  bool theme_notifying;
  bool theme_buffered;         // messages already in libdbus when the worker hands over
  Array<SystemTheme> pending_themes;
  Array<XWindow> theme_targets;
  String portal_owner;
  SystemTheme theme_files;    // what the files said
  util::PortalAppearance portal;
  ThemeQuery* theme_query;    // the portal query of init, while its worker runs
  DBusApi* theme_bus;         // then its private session bus connection, for SettingChanged
  u32 theme_serial;           // the ReadAll call, while its answer is pending
  Atom gtk_theme_variant;
  Atom settings_selection, settings_property, settings_manager;
  XWindow settings_owner;
  bool settings_dirty;
  i32 settings_dark = -1, process_dark = -1;
} g;

constexpr u64 kDoubleClickNs = 500000000ull;  // X has no system setting outside desktop environments
constexpr i32 kDoubleClickPx = 4;
constexpr int kStepMs = 1000;  // a selection owner must answer each request within this
static int step_ms() { return g.test_step_ms ? g.test_step_ms : kStepMs; }
// A hung owner is asked again after this (one step per that long at worst, should it stay hung).
constexpr u64 kHungNs = 30000000000ull;
// Reap silent requestor windows on demand, without an idle timer. Cap their number even
// when several owners time out inside the retention interval.
constexpr u64 kPendingNs = 60000000000ull;
constexpr u32 kMaxPending = 32;

static Key map_keysym(KeySym k) {
  if (k >= XK_a && k <= XK_z) return (Key)((int)Key::A + (int)(k - XK_a));
  if (k >= XK_A && k <= XK_Z) return (Key)((int)Key::A + (int)(k - XK_A));
  if (k >= XK_0 && k <= XK_9) return (Key)((int)Key::Num0 + (int)(k - XK_0));
  if (k >= XK_F1 && k <= XK_F24) return (Key)((int)Key::F1 + (int)(k - XK_F1));
  if (k >= XK_KP_0 && k <= XK_KP_9) return (Key)((int)Key::Kp0 + (int)(k - XK_KP_0));
  switch (k) {
    case XK_Escape: return Key::Escape;
    case XK_Return: return Key::Enter;
    case XK_Tab:
    case XK_ISO_Left_Tab: return Key::Tab;
    case XK_BackSpace: return Key::Backspace;
    case XK_Insert: return Key::Insert;
    case XK_Delete: return Key::Delete;
    case XK_Left: return Key::Left;
    case XK_Right: return Key::Right;
    case XK_Up: return Key::Up;
    case XK_Down: return Key::Down;
    case XK_Prior: return Key::PageUp;
    case XK_Next: return Key::PageDown;
    case XK_Home: return Key::Home;
    case XK_End: return Key::End;
    case XK_space: return Key::Space;
    case XK_Caps_Lock: return Key::CapsLock;
    case XK_Scroll_Lock: return Key::ScrollLock;
    case XK_Num_Lock: return Key::NumLock;
    case XK_Print: return Key::PrintScreen;
    case XK_Pause: return Key::Pause;
    case XK_Menu: return Key::Menu;
    case XK_Shift_L:
    case XK_Shift_R: return Key::Shift;
    case XK_Control_L:
    case XK_Control_R: return Key::Control;
    case XK_Alt_L:
    case XK_Alt_R:
    case XK_Meta_L:
    case XK_Meta_R: return Key::Alt;
    case XK_Super_L:
    case XK_Super_R: return Key::Super;
    case XK_minus: return Key::Minus;
    case XK_equal: return Key::Equal;
    case XK_bracketleft: return Key::LeftBracket;
    case XK_bracketright: return Key::RightBracket;
    case XK_backslash: return Key::Backslash;
    case XK_semicolon: return Key::Semicolon;
    case XK_apostrophe: return Key::Apostrophe;
    case XK_comma: return Key::Comma;
    case XK_period: return Key::Period;
    case XK_slash: return Key::Slash;
    case XK_grave: return Key::Grave;
    case XK_KP_Decimal: return Key::KpDecimal;
    case XK_KP_Divide: return Key::KpDivide;
    case XK_KP_Multiply: return Key::KpMultiply;
    case XK_KP_Subtract: return Key::KpSubtract;
    case XK_KP_Add: return Key::KpAdd;
    case XK_KP_Enter: return Key::KpEnter;
    default: return Key::Unknown;
  }
}

static u8 mods_of(unsigned state) {
  u8 m = 0;
  if (state & ShiftMask) m |= ModShift;
  if (state & ControlMask) m |= ModCtrl;
  if (state & Mod1Mask) m |= ModAlt;
  if (state & Mod4Mask) m |= ModSuper;
  return m;
}

static Window* find(XWindow xw) {
  for (Window* w = g.windows; w; w = w->next)
    if (w->xwin == xw && !w->dead) return w;
  return nullptr;
}

static bool window_alive(const Window* w, XWindow xwin) { return xwin && find(xwin) == w; }

static void emit(Window* w, Event e) {
  if (w->dead || !w->shown) return;
  e.time = time_ns();
  w->app->on_event(w, e);
}

static void emit_text(Window* w, u32 cp, u8 mods) {
  char buf[4];
  u32 n = utf8_encode(cp, buf);
  emit(w, {.kind = EventKind::Text, .mods = mods, .codepoint = cp, .text = Str(buf, n)});
}

// Committed text: a Text event per code point (control characters arrive as keys only).
static void emit_committed(Window* w, Str s, u8 mods) {
  for (usize i = 0; i < s.len() && !w->dead;) {
    u32 cp;
    i += utf8_decode(s.ptr + i, s.len() - i, &cp);
    if (cp >= 32 && cp != 127) emit_text(w, cp, mods);
  }
}

static void frame(Window* w, u64 due_time = 0) {
  if (w->rendering || w->dead || !w->shown || !w->mapped || w->minimized) return;
  bool wake = w->requests.take_wake(due_time);
  w->rendering = true;
  {
    PostedHold hold;  // a loop pumped inside the frame runs no posted task
    w->counts.dispatch(w, wake, w->app, w->dead);
  }
  w->rendering = false;
  XFlush(g.dpy);  // the backend's drawing requests leave now
}

static u8 button_bit(MouseButton b) { return (u8)(1u << (u32)b); }

static u8 count_click(Window* w, Window::ClickHistory& h, MouseButton b, i32 x, i32 y, Time xtime = 0, int source = 0) {
  u64 now = time_ns();
  i32 slop = (i32)((f32)kDoubleClickPx * w->scale + 0.5f);
  bool within =
      (xtime && h.has_xtime) ? ((u32)(xtime - h.xtime) <= (u32)(kDoubleClickNs / 1000000ull)) : (now - h.time <= kDoubleClickNs);
  bool repeat = b == h.button && source == h.source && within && abs(x - h.x) <= slop && abs(y - h.y) <= slop;
  h.clicks = repeat ? (u8)min(h.clicks + 1, 255) : 1;
  h.button = b;
  h.time = now;
  h.xtime = xtime;
  h.has_xtime = xtime != 0;
  h.x = x;
  h.y = y;
  h.source = source;
  return h.clicks;
}

// ---------------------------------------------------------------------------------------------
// Input method (XIM). On-the-spot when the input method offers preedit callbacks (the app draws
// the composition), else over-the-spot (it draws it at XNSpotLocation), else root window style.

// committed: the text the Text events after it carry (empty: the composition was cancelled).
static void ime_end(Window* w, Str committed = {}) {
  if (!w->composing) return;
  w->composing = false;
  w->preedit.clear();
  emit(w, {.kind = EventKind::CompositionEnd, .text = util::ime_committed(scratch(), committed)});
}

static void ime_emit_update(Window* w) {
  ArenaScope scope(scratch());
  util::ImeText t = w->preedit.text(scratch());
  if (!w->composing) {
    if (!t.text.len()) return;  // composing starts with the first character
    w->composing = true;
    emit(w, {.kind = EventKind::CompositionStart});
  }
  emit(w, {.kind = EventKind::CompositionUpdate, .text = t.text, .caret = t.caret, .segments = t.segments});
}

static int preedit_start(XIC, XPointer client, XPointer) {
  ((Window*)client)->preedit.clear();
  return -1;  // no length limit
}

static int preedit_done(XIC, XPointer client, XPointer) {
  ime_end((Window*)client);
  return 0;
}

// The text of an XIMText as code points in scratch (multibyte in the locale's encoding, or wide
// characters).
static u32 xim_text(const XIMText* t, u32** out) {
  *out = nullptr;
  if (!t || (!t->encoding_is_wchar && !t->string.multi_byte) || (t->encoding_is_wchar && !t->string.wide_char)) return 0;
  if (t->encoding_is_wchar) {
    u32* cps = arena_array<u32>(scratch(), t->length + 1u);
    for (u32 i = 0; i < t->length; i++) cps[i] = (u32)t->string.wide_char[i];
    *out = cps;
    return t->length;
  }
  const char* s = t->string.multi_byte;
  usize n = strlen(s);
  u32* cps = arena_array<u32>(scratch(), n + 1);
  u32 count = 0;
  mbstate_t st = {};
  for (usize i = 0; i < n;) {
    wchar_t wc = 0;
    size_t k = mbrtowc(&wc, s + i, n - i, &st);
    if (k == (size_t)-1 || k == (size_t)-2) {  // not the locale's encoding: take it as UTF-8
      u32 cp;
      i += utf8_decode(s + i, n - i, &cp);
      cps[count++] = cp;
      st = {};
      continue;
    }
    cps[count++] = (u32)wc;
    i += k ? k : 1;
  }
  *out = cps;
  return count;
}

static int preedit_draw(XIC, XPointer client, XPointer call) {
  Window* w = (Window*)client;
  auto* d = (XIMPreeditDrawCallbackStruct*)call;
  if (!d) return 0;
  ArenaScope scope(scratch());
  u32* cps = nullptr;
  u32 n = xim_text(d->text, &cps);
  const unsigned long* fb = d->text ? d->text->feedback : nullptr;
  if (d->text && !cps && fb) {
    w->preedit.draw(d->caret, d->chg_first, d->chg_length, nullptr, fb, d->text->length);  // highlight change only
  } else {
    w->preedit.draw(d->caret, d->chg_first, d->chg_length, cps, fb, n);
  }
  ime_emit_update(w);
  return 0;
}

static int preedit_caret(XIC, XPointer client, XPointer call) {
  Window* w = (Window*)client;
  auto* c = (XIMPreeditCaretCallbackStruct*)call;
  if (!c) return 0;
  c->position = w->preedit.move_caret(c->position, (i32)c->direction);
  if (w->composing) ime_emit_update(w);
  return 0;
}

static void ime_set_spot(Window* w) {
  if (!w->ic || !w->ime_rect_set) return;
  XPoint spot = {(short)lroundf(w->ime_rect.x0 * w->scale), (short)lroundf(w->ime_rect.y1 * w->scale)};
  XVaNestedList list = XVaCreateNestedList(0, XNSpotLocation, &spot, (void*)0);
  XSetICValues(w->ic, XNPreeditAttributes, list, (void*)0);  // ignored by input methods without it
  XFree(list);
}

static void ime_create_context(Window* w) {
  if (w->ic || !g.im || w->dead || !w->xwin) return;
  XIMStyle style = g.im_style;
  if (style & XIMPreeditCallbacks) {
    XICProc procs[4] = {preedit_start, preedit_done, preedit_draw, preedit_caret};
    for (int i = 0; i < 4; i++) w->preedit_cb[i] = {(XPointer)w, procs[i]};
    XVaNestedList list = XVaCreateNestedList(0, XNPreeditStartCallback, &w->preedit_cb[0], XNPreeditDoneCallback,
                                             &w->preedit_cb[1], XNPreeditDrawCallback, &w->preedit_cb[2],
                                             XNPreeditCaretCallback, &w->preedit_cb[3], (void*)0);
    w->ic = XCreateIC(g.im, XNInputStyle, style, XNClientWindow, w->xwin, XNFocusWindow, w->xwin, XNPreeditAttributes, list,
                      (void*)0);
    XFree(list);
  } else if (style & XIMPreeditPosition) {
    XPoint spot = {0, 0};
    XVaNestedList list = XVaCreateNestedList(0, XNSpotLocation, &spot, XNFontSet, g.fontset, (void*)0);
    w->ic = XCreateIC(g.im, XNInputStyle, style, XNClientWindow, w->xwin, XNFocusWindow, w->xwin, XNPreeditAttributes, list,
                      (void*)0);
    XFree(list);
  }
  if (!w->ic)  // the root window style every input method supports
    w->ic = XCreateIC(g.im, XNInputStyle, XIMPreeditNothing | XIMStatusNothing, XNClientWindow, w->xwin, XNFocusWindow,
                      w->xwin, (void*)0);
  if (!w->ic) return;
  long filter = 0;
  if (!XGetICValues(w->ic, XNFilterEvents, &filter, (void*)0) && filter) XSelectInput(g.dpy, w->xwin, w->event_mask | filter);
  ime_set_spot(w);
  if (w->focused && w->ime_enabled) XSetICFocus(w->ic);
}

static void im_destroyed(XIM, XPointer, XPointer);

static void im_open() {
  if (g.im) return;
  g.im = XOpenIM(g.dpy, nullptr, nullptr, nullptr);
  if (!g.im) return;
  XIMCallback destroy = {nullptr, im_destroyed};
  XSetIMValues(g.im, XNDestroyCallback, &destroy, (void*)0);
  // The richest style offered: preedit callbacks, then over-the-spot (needs a font set), then the
  // root window style.
  XIMStyles* styles = nullptr;
  g.im_style = XIMPreeditNothing | XIMStatusNothing;
  if (!XGetIMValues(g.im, XNQueryInputStyle, &styles, (void*)0) && styles) {
    bool callbacks = false, position = false;
    for (unsigned short i = 0; i < styles->count_styles; i++) {
      XIMStyle s = styles->supported_styles[i];
      callbacks |= s == (XIMPreeditCallbacks | XIMStatusNothing);
      position |= s == (XIMPreeditPosition | XIMStatusNothing);
    }
    XFree(styles);
    if (callbacks) {
      g.im_style = XIMPreeditCallbacks | XIMStatusNothing;
    } else if (position) {
      char** missing = nullptr;
      int count = 0;
      char* def = nullptr;
      if (!g.fontset) g.fontset = XCreateFontSet(g.dpy, "-*-*-medium-r-normal--*-140-*-*-*-*-*-*,*", &missing, &count, &def);
      if (missing) XFreeStringList(missing);
      if (g.fontset) g.im_style = XIMPreeditPosition | XIMStatusNothing;
    }
  }
  for (Window* w = g.windows; w; w = w->next) ime_create_context(w);
}

static void im_instantiated(Display*, XPointer, XPointer) { im_open(); }

// The input method server went away: its contexts are gone. Reopen when one comes back.
static void im_destroyed(XIM, XPointer, XPointer) {
  g.im = nullptr;
  for (Window* w = g.windows; w; w = w->next) {
    w->ic = nullptr;
    ime_end(w);
  }
  XRegisterIMInstantiateCallback(g.dpy, nullptr, nullptr, nullptr, im_instantiated, nullptr);
}

// The input method opens on the first focus: XOpenIM reads the compose tables or talks to the
// input method server, milliseconds startup does not need to pay.
static void im_ensure(Window* w) {
  if (!g.im_tried) {
    g.im_tried = true;
    im_open();
    if (!g.im) XRegisterIMInstantiateCallback(g.dpy, nullptr, nullptr, nullptr, im_instantiated, nullptr);
  }
  ime_create_context(w);
}

void window_set_ime_rect(Window* w, Rect caret) {
  if (w->dead) return;
  w->ime_rect = caret;
  w->ime_rect_set = true;
  ime_set_spot(w);
}

void window_ime_finish(Window* w, bool commit) {
  if (w->dead || !w->composing) return;
  ArenaScope scope(scratch());
  String text;
  if (w->ic) {
    // Resetting returns the preedit (the input method's own commit, if any, follows as a key).
    char* s = Xutf8ResetIC(w->ic);
    if (s) {
      text.append(cstr(s));
      XFree(s);
    }
  }
  if (!text.len()) text.append(w->preedit.text(scratch()).text);
  ime_end(w, commit ? text.str() : Str());
  if (commit) emit_committed(w, text.str(), 0);
}

void window_set_ime_enabled(Window* w, bool enabled) {
  if (w->dead || enabled == w->ime_enabled) return;
  if (!enabled) window_ime_finish(w, true);
  w->ime_enabled = enabled;
  if (w->ic && w->focused) {
    if (enabled) XSetICFocus(w->ic);
    else XUnsetICFocus(w->ic);
  }
}

static void key_event(Window* w, XKeyEvent& ev, bool down) {
  if (ev.time) g.last_time = ev.time;
  u32 code = ev.keycode & 255;
  u8 mods = mods_of(ev.state);
  // Keycode 0: text an input method committed, not a key.
  if (code) {
    bool held = (w->keys_down[code >> 3] >> (code & 7)) & 1;
    if (down) w->keys_down[code >> 3] |= (u8)(1u << (code & 7));
    else w->keys_down[code >> 3] &= (u8) ~(1u << (code & 7));
    Key key = map_keysym(XLookupKeysym(&ev, 0));
    emit(w, {.kind = down ? EventKind::KeyDown : EventKind::KeyUp, .mods = mods, .key = key, .repeat = down && held});
  }
  if (!down || w->dead) return;
  // Committed text: control characters and Control/Alt/Super key presses arrive as keys only, like
  // on Windows. Still run Xutf8LookupString so the input method keeps its state; AltGr uses Mod5
  // and input method commits arrive with keycode 0.
  char stack[64];
  char* buf = stack;
  int cap = (int)sizeof stack, n = 0;
  KeySym sym = 0;
  ArenaScope scope(scratch());
  if (w->ic) {
    Status status = 0;
    auto lookup = g.test_utf8_lookup ? g.test_utf8_lookup : Xutf8LookupString;
    n = lookup(w->ic, &ev, buf, cap, &sym, &status);
    if (status == XBufferOverflow) {  // a long commit from an input method
      cap = n + 1;
      buf = arena_array<char>(scratch(), (usize)cap);
      n = lookup(w->ic, &ev, buf, cap, &sym, &status);
    }
    if (status != XLookupChars && status != XLookupBoth) n = 0;
  } else {
    n = XLookupString(&ev, buf, cap, &sym, nullptr);  // Latin-1 without an input method
    if (n > 0) {
      Str latin = util::latin1_to_utf8(scratch(), Str(buf, (usize)n));
      buf = (char*)latin.ptr;
      n = (int)latin.len();
    }
  }
  if (n <= 0 || (code && (mods & (ModCtrl | ModAlt | ModSuper)))) return;
  ime_end(w, Str(buf, (usize)n));  // a commit ends the composition first
  emit_committed(w, Str(buf, (usize)n), code ? mods : 0);
}

static void xi_flush_select(Window* w);

static void button_event(Window* w, XButtonEvent& ev, bool down, int xi_master = 0, int xi_source = 0) {
  if (ev.time) g.last_time = ev.time;
  w->mouse = {(f32)ev.x / w->scale, (f32)ev.y / w->scale};
  // Buttons 4 to 7 are wheel notches (vertical, then horizontal), sent as press and release pairs.
  if (ev.button >= 4 && ev.button <= 7) {
    if (!down) return;
    V2 wheel = ev.button == 4 ? V2{0, 1} : ev.button == 5 ? V2{0, -1} : ev.button == 6 ? V2{-1, 0} : V2{1, 0};
    emit(w, {.kind = EventKind::Wheel, .mods = mods_of(ev.state), .pos = w->mouse, .wheel = wheel});
    return;
  }
  MouseButton b = ev.button == 1   ? MouseButton::Left
                  : ev.button == 2 ? MouseButton::Middle
                  : ev.button == 3 ? MouseButton::Right
                  : ev.button == 8 ? MouseButton::X1
                  : ev.button == 9 ? MouseButton::X2
                                   : MouseButton::None;
  if (b == MouseButton::None) return;
  u8 bit = button_bit(b);
  u32 idx = (u32)b;
  if (down) {
    bool concurrent = !w->contacts.empty();
    w->buttons |= bit;
    if (xi_master > 0) w->xi_buttons |= bit;
    else w->xi_buttons &= (u8)~bit;
    if (idx < IW_COUNT(w->mouse_master)) {
      w->mouse_master[idx] = xi_master;
      w->mouse_source[idx] = xi_source;
    }
    if (ev.button >= 1 && ev.button <= 3) w->drag_source = {0, xi_master, 1u << (ev.button - 1), b};
    u8 clicks = 1;
    if (concurrent) w->click = {};
    else clicks = count_click(w, w->click, b, ev.x, ev.y, ev.time);
    emit(w, {.kind = EventKind::MouseDown, .mods = mods_of(ev.state), .button = b, .clicks = clicks, .pos = w->mouse});
  } else if (w->buttons & bit) {
    w->buttons &= (u8)~bit;
    w->xi_buttons &= (u8)~bit;
    if (idx < IW_COUNT(w->mouse_master)) {
      w->mouse_master[idx] = 0;
      w->mouse_source[idx] = 0;
    }
    if (w->drag_source.xi_source == 0 && w->drag_source.button == b) w->drag_source = {};
    emit(w, {.kind = EventKind::MouseUp, .mods = mods_of(ev.state), .button = b, .pos = w->mouse});
    if (!w->dead) xi_flush_select(w);
  }
}

// ---------------------------------------------------------------------------------------------
// Selections: the owner side

static Atom intern(Str name, bool only_if_exists = false) {
  ArenaScope scope(scratch());
  return XInternAtom(g.dpy, util::cstr_dup(scratch(), name), only_if_exists ? True : False);
}

static void intern_atoms() {
  const char* names[] = {"CLIPBOARD", "TARGETS", "MULTIPLE", "TIMESTAMP", "INCR", "ATOM_PAIR", "SAVE_TARGETS",
                         "CLIPBOARD_MANAGER", "TEXT", "COMPOUND_TEXT", "text/plain", "text/plain;charset=utf-8", "text/html",
                         "image/png", "image/bmp", "text/uri-list", "x-special/gnome-copied-files",
                         "x-kde-passwordManagerHint", "application/x-kde-cutselection", "IW_SELECTION", "XdndAware", "XdndEnter", "XdndPosition", "XdndStatus", "XdndLeave", "XdndDrop",
                         "XdndFinished", "XdndSelection", "XdndTypeList", "XdndActionCopy", "XdndActionMove", "XdndActionLink",
                         "XdndActionAsk", "XdndActionList", "XdndProxy"};
  static_assert(sizeof(g.a) == sizeof(Atom) * IW_COUNT(names), "an atom name for every atom");
  XInternAtoms(g.dpy, (char**)names, (int)IW_COUNT(names), False, (Atom*)&g.a);
}

// The helper owns the app's selections and parents the unmapped conversion requestors.
static bool ensure_helper() {
  if (g.helper) return true;
  if (!g.dpy) return false;
  XSetWindowAttributes a = {};
  a.event_mask = PropertyChangeMask;
  g.helper = XCreateWindow(g.dpy, g.root, -10, -10, 1, 1, 0, CopyFromParent, InputOnly, CopyFromParent, CWEventMask, &a);
  long max_units = XExtendedMaxRequestSize(g.dpy);
  if (!max_units) max_units = XMaxRequestSize(g.dpy);
  g.chunk = min<usize>((usize)max_units * 4 - 1024, 256 * 1024);
  if (!g.helper) return false;
  return true;
}

static Atom selection_atom(Selection s) {
  if (s == Selection::Primary) return g.test_clipboard ? g.test_primary_sel : XA_PRIMARY;
  return g.test_clipboard ? g.test_clipboard_sel : g.a.clipboard;
}

static Owned* owned_slot(Atom selection) {
  if (!selection) return nullptr;
  if (selection == XA_PRIMARY || selection == g.test_primary_sel) return &g.owned[1];
  if (selection == g.a.clipboard || selection == g.test_clipboard_sel) return &g.owned[0];
  if (selection == g.a.xdnd_selection || selection == g.test_xdnd_sel) return &g.owned[2];
  return nullptr;
}

// A server timestamp: the time of a property change on the helper window (ICCCM wants a real
// time for selection ownership, and no input event may have come yet).
static Bool is_helper_property(Display*, XEvent* ev, XPointer) {
  return ev->type == kXPropertyNotify && ev->xproperty.window == g.helper && ev->xproperty.atom == g.a.timestamp;
}
static Time server_time() {
  unsigned char zero = 0;
  XChangeProperty(g.dpy, g.helper, g.a.timestamp, g.a.timestamp, 8, PropModeAppend, &zero, 0);
  XEvent ev;
  XIfEvent(g.dpy, &ev, is_helper_property, nullptr);
  return ev.xproperty.time;
}
// The time of the input event behind the current action (what ICCCM asks for), else the server's.
static Time event_time() { return g.last_time ? g.last_time : server_time(); }

// The targets the owned data offers, in order of preference.
static u32 owned_targets(const Owned& o, Atom* out, u32 cap) {
  u32 n = 0;
  auto add = [&](Atom a) {
    if (n < cap) out[n++] = a;
  };
  add(g.a.targets);
  add(g.a.multiple);
  add(g.a.timestamp);
  add(g.a.save_targets);
  const TransferData& d = o.data;
  if (d.text.len()) {
    add(g.utf8_string);
    add(g.a.text_plain_utf8);
    add(g.a.text_plain);
    add(XA_STRING);
    add(g.a.text);
  }
  if (d.html.len()) add(g.a.text_html);
  if (d.png.len) add(g.a.image_png);
  if (d.files.len) {
    add(g.a.uri_list);
    add(g.a.gnome_files);
    if (d.files_effect == DropMove) add(g.a.kde_cut);  // Dolphin's mark of a cut
  }
  for (const CustomData& c : d.custom) add(intern(c.type));
  if (d.sensitive) add(g.a.password_hint);
  return n;
}

// The bytes owned data gives for target, in a; false when it does not offer it.
static bool owned_bytes(const Owned& o, Atom target, Arena& a, Slice<const u8>* out, Atom* type) {
  const TransferData& d = o.data;
  auto bytes = [&](Str s) { *out = {(const u8*)s.ptr, s.len()}; };
  *type = target;
  if (d.text.len() && (target == g.utf8_string || target == g.a.text_plain_utf8 || target == g.a.text || target == g.a.text_plain)) {
    if (target == g.a.text) *type = g.utf8_string;
    bytes(d.text);
    return true;
  }
  if (d.text.len() && target == XA_STRING) {  // Latin-1: other characters become '?'
    char* s = arena_array<char>(a, d.text.len());
    usize n = 0;
    for (usize i = 0; i < d.text.len();) {
      u32 cp;
      i += utf8_decode(d.text.ptr + i, d.text.len() - i, &cp);
      s[n++] = cp < 256 ? (char)cp : '?';
    }
    bytes(Str(s, n));
    return true;
  }
  if (d.html.len() && target == g.a.text_html) {
    // The charset up front: readers (Firefox, Chrome) otherwise guess.
    static const char kMeta[] = "<meta charset=\"utf-8\">";
    char* s = arena_array<char>(a, sizeof kMeta - 1 + d.html.len());
    memcpy(s, kMeta, sizeof kMeta - 1);
    memcpy(s + sizeof kMeta - 1, d.html.ptr, d.html.len());
    bytes(Str(s, sizeof kMeta - 1 + d.html.len()));
    return true;
  }
  if (d.png.len && target == g.a.image_png) {
    *out = d.png;
    return true;
  }
  if (d.files.len && target == g.a.uri_list) {
    bytes(util::uri_list_encode(a, d.files));
    return true;
  }
  if (d.files.len && target == g.a.gnome_files) {  // what Nautilus pastes files from: "copy" or "cut"
    bytes(util::sanitize_utf8(a, util::gnome_copied_files_encode(a, d.files, d.files_effect)));
    return true;
  }
  if (d.files.len && d.files_effect == DropMove && target == g.a.kde_cut) {
    bytes("1");
    return true;
  }
  if (d.sensitive && target == g.a.password_hint) {
    bytes("secret");
    return true;
  }
  for (const CustomData& c : d.custom) {
    if (intern(c.type) != target) continue;
    *out = c.bytes;
    return true;
  }
  return false;
}

static bool is_known_owner(XWindow w);

static i32 subscription_index(XWindow w) {
  for (u32 i = 0; i < g.subscriptions.len; i++)
    if (g.subscriptions[i].window == w) return (i32)i;
  return -1;
}

static Bool is_window_destroy(Display*, XEvent* e, XPointer arg) {
  return e->type == kXDestroyNotify && e->xdestroywindow.window == *(XWindow*)arg;
}

// X11 has no conditional ChangeProperty. Serialize the final generation check and the write
// at the server; never wait for another client or stage the transfer payload while holding it.
struct SelectionPublication {
  SelectionPublication() { XGrabServer(g.dpy); }
  ~SelectionPublication() { XUngrabServer(g.dpy); XFlush(g.dpy); }
};

static bool same_requestor(unsigned long generation, unsigned long live_generation, bool destroyed) {
  return generation && generation == live_generation && !destroyed;
}

template<class Writer>
static bool publish_chunk(const Incr& transfer, bool still_owner, unsigned long live, bool destroyed, Writer write) {
  return same_requestor(transfer.generation, live, destroyed) && transfer.binding.publish(still_owner, write);
}

static bool requestor_destroy_queued(XWindow w) {
  XEvent e;
  if (!XCheckIfEvent(g.dpy, &e, is_window_destroy, (XPointer)&w)) return false;
  XPutBackEvent(g.dpy, &e);
  return true;
}

template<class Writer>
static bool publish_initial(SelectionBinding binding, Writer write) {
  SelectionPublication publication;
  return binding.publish(binding.slot && XGetSelectionOwner(g.dpy, binding.slot->selection) == g.helper, write);
}

// Owner watches and outgoing transfers share this connection's single mask for a peer.
// The attribute reply also queues earlier destructions before we consult the saved baseline.
static bool update_subscription_locked(XWindow w, bool owner, bool sending = false) {
  g.watching = w;
  g.watch_failed = false;
  XWindowAttributes attr = {};
  bool live = XGetWindowAttributes(g.dpy, w, &attr);
  // Leave cleanup to normal dispatch. This function can run while callers iterate the
  // pending/transfer tables; recursively removing another entry would invalidate that walk.
  i32 index = subscription_index(w);
  if (!live || (index >= 0 && requestor_destroy_queued(w))) {
    g.watching = 0;
    return false;
  }
  for (Incr* t : g.incr) sending |= t->requestor == w;
  bool settings = w == g.settings_owner;
  if (index < 0 && !owner && !sending && !settings) {
    g.watching = 0;
    return true;
  }

  long baseline = index < 0 ? attr.your_event_mask : g.subscriptions[index].baseline;
  long mask = baseline | ((owner || sending || settings) ? StructureNotifyMask : 0) |
              ((sending || settings) ? PropertyChangeMask : 0);
  unsigned long serial = mask == attr.your_event_mask ? LastKnownRequestProcessed(g.dpy) : NextRequest(g.dpy);
  if (mask != attr.your_event_mask) {
    XSelectInput(g.dpy, w, mask);
    XSync(g.dpy, False);
  }
  g.watching = 0;
  if (g.watch_failed) return false;
  if (index < 0) g.subscriptions.push({w, baseline, serial});
  else if (!owner && !sending && !settings) g.subscriptions.remove_swap((u32)index);
  return true;
}

static bool update_subscription(XWindow w, bool owner) {
  SelectionPublication publication;
  return update_subscription_locked(w, owner);
}

static void incr_finish(u32 i) {
  Incr* t = g.incr[i];
  g.incr.remove_swap(i);
  update_subscription(t->requestor, is_known_owner(t->requestor));
  heap_delete(t);
}

// Writes the answer to a request into the requestor's property, in chunks when large.
static bool send_bytes(SelectionBinding binding, XWindow req, Atom prop, Atom type, Slice<const u8> b) {
  if (b.len <= g.chunk) {
    return publish_initial(binding, [&] { XChangeProperty(g.dpy, req, prop, type, 8, PropModeReplace, b.data, (int)b.len); });
  }
  unsigned long generation, header;
  {
    SelectionPublication publication;
    bool current = binding.slot && XGetSelectionOwner(g.dpy, binding.slot->selection) == g.helper;
    if (!binding.current(current)) return false;
    if (!update_subscription_locked(req, is_known_owner(req), true)) return false;
    generation = g.subscriptions[subscription_index(req)].serial;
    header = NextRequest(g.dpy);
    long size = (long)b.len;
    if (!binding.publish(current, [&] {
          XChangeProperty(g.dpy, req, prop, g.a.incr, 32, PropModeReplace, (const unsigned char*)&size, 1);
        })) return false;
  }
  Incr* t = heap_new<Incr>();
  t->binding = binding;
  t->requestor = req;
  t->property = prop;
  t->type = type;
  t->bytes.append(b.data, (u32)b.len);
  t->last_ns = time_ns();
  t->generation = generation;
  g.incr.push(t);
  t->serial = header;
  return true;
}

// The requestor deleted the property: the next chunk, or the empty one that ends the transfer.
static bool incr_continue(const XPropertyEvent& ev) {
  if (ev.state != PropertyDelete) return false;
  for (u32 i = 0; i < g.incr.len; i++) {
    Incr* t = g.incr[i];
    if (t->requestor != ev.window || t->property != ev.atom || ev.serial < t->serial) continue;
    usize n = min(g.chunk, (usize)t->bytes.len - t->pos);
    bool published = false;
    {
      SelectionPublication publication;
      bool current = XGetSelectionOwner(g.dpy, t->binding.slot->selection) == g.helper;  // also fences the grab
      i32 index = subscription_index(t->requestor);
      unsigned long live = index < 0 ? 0 : g.subscriptions[index].serial;
      published = publish_chunk(*t, current, live, requestor_destroy_queued(t->requestor), [&] {
        XChangeProperty(g.dpy, t->requestor, t->property, t->type, 8, PropModeReplace, t->bytes.data + t->pos, (int)n);
      });
    }
    if (!published) {
      incr_finish(i);
      return true;
    }
    t->pos += n;
    t->last_ns = time_ns();
    if (n == 0) incr_finish(i);
    return true;
  }
  return false;
}

// Transfers whose requestor stopped asking (it quit): dropped after 5 s.
static void incr_expire() {
  u64 now = time_ns();
  for (u32 i = g.incr.len; i-- > 0;)
    if (now - g.incr[i]->last_ns > 5000000000ull) incr_finish(i);
}

static bool convert_owned(SelectionBinding binding, XWindow req, Atom target, Atom prop) {
  const Owned& o = *binding.slot;
  if (target == g.a.targets) {
    Atom list[64];
    u32 n = owned_targets(o, list, IW_COUNT(list));
    return publish_initial(binding, [&] {
      XChangeProperty(g.dpy, req, prop, XA_ATOM, 32, PropModeReplace, (const unsigned char*)list, (int)n);
    });
  }
  if (target == g.a.timestamp) {
    long t = (long)o.time;
    return publish_initial(binding, [&] {
      XChangeProperty(g.dpy, req, prop, XA_INTEGER, 32, PropModeReplace, (const unsigned char*)&t, 1);
    });
  }
  if (target == g.a.save_targets) {  // the clipboard manager confirms: an empty NULL-typed answer
    return publish_initial(binding, [&] { XChangeProperty(g.dpy, req, prop, 0, 32, PropModeReplace, nullptr, 0); });
  }
  ArenaScope scope(scratch());
  Slice<const u8> b;
  Atom type;
  if (!owned_bytes(o, target, scratch(), &b, &type)) return false;
  return send_bytes(binding, req, prop, type, b);
}

static void selection_request(const XSelectionRequestEvent& r) {
  XEvent reply = {};
  reply.xselection.type = kXSelectionNotify;
  reply.xselection.display = g.dpy;
  reply.xselection.requestor = r.requestor;
  reply.xselection.selection = r.selection;
  reply.xselection.target = r.target;
  reply.xselection.time = r.time;
  reply.xselection.property = 0;  // refused unless converted
  Owned* o = owned_slot(r.selection);
  SelectionBinding binding = bind_selection(o, r.serial);
  // ICCCM: refuse requests from before the app owned the selection.
  if (binding.generation && (r.time == CurrentTime || r.time >= o->time)) {
    Atom prop = r.property ? r.property : r.target;  // obsolete requestors send no property
    if (r.target == g.a.multiple) {
      // MULTIPLE: pairs of (target, property) in the requestor's property; failures become None.
      Atom type = 0;
      int format = 0;
      unsigned long count = 0, after = 0;
      unsigned char* data = nullptr;
      if (XGetWindowProperty(g.dpy, r.requestor, prop, 0, 0x1FFFFFFF, False, AnyPropertyType, &type, &format, &count, &after,
                             &data) == Success &&
          data && format == 32) {
        Atom* pairs = (Atom*)data;
        for (unsigned long i = 0; i + 1 < count; i += 2)
          if (!convert_owned(binding, r.requestor, pairs[i], pairs[i + 1])) pairs[i + 1] = 0;
        if (publish_initial(binding, [&] { XChangeProperty(g.dpy, r.requestor, prop, type, 32, PropModeReplace, data, (int)count); }))
          reply.xselection.property = prop;
      }
      if (data) XFree(data);
    } else if (convert_owned(binding, r.requestor, r.target, prop)) {
      reply.xselection.property = prop;
    }
  }
  auto notify = [&] { XSendEvent(g.dpy, r.requestor, False, NoEventMask, &reply); };
  if (!reply.xselection.property || !publish_initial(binding, notify)) {
    reply.xselection.property = 0;
    notify();
  }
  XFlush(g.dpy);
}

static void lose_selection(Atom selection) {
  Owned* o = owned_slot(selection);
  if (!o || !o->owned) return;
  o->owned = false;
  o->data = {};
  arena_reset(o->arena, 0);
  if (o != &g.owned[2]) g.clip_changes++;  // a drag's data is not the clipboard
}

// Another client took a selection, or the clear is stale: queued before the app took the selection
// again, possibly within the same server millisecond (so timestamps cannot tell). The owner can.
static void selection_cleared(const XSelectionClearEvent& c) {
  if (XGetSelectionOwner(g.dpy, c.selection) == g.helper) return;
  lose_selection(c.selection);
}

// Hung owners (Hung) and the requests that timed out (Pending).
static void release_owner_watch(XWindow owner) {
  if (!is_known_owner(owner)) update_subscription(owner, false);
}

static bool is_hung(XWindow owner, Atom selection) {
  for (u32 i = 0; i < g.hung.len; i++) {
    if (g.hung[i].owner != owner || g.hung[i].selection != selection) continue;
    if (time_ns() - g.hung[i].since < kHungNs) return true;
    g.hung.remove(i);  // asked again: one more step at worst
    release_owner_watch(owner);
    return false;
  }
  return false;
}

// Signs of life from owner: it is asked again.
static void owner_alive(XWindow owner, Atom selection) {
  for (u32 i = 0; i < g.hung.len; i++) {
    if (g.hung[i].owner != owner || g.hung[i].selection != selection) continue;
    g.hung.remove(i);
    return;
  }
}

// The owner's window is gone (a DestroyNotify at serial): forgotten, since its id may be the next
// client's. Its requestor windows are destroyed, not reused (the owner window may have
// gone without the app). A notice from before the watch began is about an earlier window that had
// the same id, and changes nothing.
static bool owner_gone(XWindow owner, unsigned long serial) {
  bool known = false;
  i32 idx = subscription_index(owner);
  if (idx >= 0 && g.subscriptions[idx].serial <= serial) {
    if (owner == g.settings_owner) {
      g.settings_owner = 0;
      g.settings_dirty = true;  // a nested clipboard wait may consume DestroyNotify; update in the main loop
    }
    g.subscriptions.remove_swap((u32)idx);
    known = true;
    for (u32 i = g.incr.len; i-- > 0;) {
      Incr* t = g.incr[i];
      if (t->requestor != owner) continue;
      g.incr.remove_swap(i);
      heap_delete(t);  // never restore a mask on a destroyed window
    }
  }
  if (g.reading_owner == owner && g.reading_serial <= serial) {
    g.reading_owner = 0;
    known = true;
  }
  for (u32 i = g.hung.len; i-- > 0;) {
    if (g.hung[i].owner != owner || g.hung[i].serial > serial) continue;
    g.hung.remove(i);
    known = true;
  }
  for (u32 i = g.pending.len; i-- > 0;) {
    if (g.pending[i].owner != owner || g.pending[i].serial > serial) continue;
    XDestroyWindow(g.dpy, g.pending[i].requestor);
    g.pending.remove(i);
    known = true;
  }
  return known;
}

// Hung, or with a request pending: its window is watched (request_timed_out).
static bool is_known_owner(XWindow w) {
  if (g.reading_owner == w) return true;
  for (const Hung& h : g.hung)
    if (h.owner == w) return true;
  for (const Pending& p : g.pending)
    if (p.owner == w) return true;
  return false;
}

// A request to owner timed out: its property stays out of use (Pending) and the owner counts as
// hung only if its pre-conversion watch still identifies the same live window.
static void request_timed_out(XWindow owner, Atom selection, XWindow requestor, bool incr) {
  if (g.reading_owner != owner) {
    XDestroyWindow(g.dpy, requestor);
    return;
  }
  unsigned long serial = g.reading_serial;
  u64 now = time_ns();
  if (g.pending.len == kMaxPending) {
    XWindow evicted = g.pending[0].owner;
    XDestroyWindow(g.dpy, g.pending[0].requestor);
    g.pending.remove(0);
    release_owner_watch(evicted);
  }
  g.pending.push({owner, selection, requestor, incr, now, serial});
  if (!is_hung(owner, selection)) g.hung.push({owner, selection, now, serial});
}

static i32 pending_index(XWindow requestor) {
  for (u32 i = 0; i < g.pending.len; i++)
    if (g.pending[i].requestor == requestor) return (i32)i;
  return -1;
}

static void release_requestor(XWindow requestor) {
  if (g.idle_requestor) XDestroyWindow(g.dpy, requestor);
  else g.idle_requestor = requestor;
}

static void pending_done(u32 i) {
  XWindow owner = g.pending[i].owner;
  release_requestor(g.pending[i].requestor);
  g.pending.remove(i);
  release_owner_watch(owner);
}

static XWindow take_requestor() {
  u64 now = time_ns();
  for (u32 i = g.pending.len; i-- > 0;) {
    if (now - g.pending[i].since <= kPendingNs) continue;
    XWindow owner = g.pending[i].owner;
    XDestroyWindow(g.dpy, g.pending[i].requestor);
    g.pending.remove(i);
    release_owner_watch(owner);
  }
  for (u32 i = g.hung.len; i-- > 0;) {
    XWindow owner = g.hung[i].owner;
    if (now - g.hung[i].since < kHungNs) continue;
    g.hung.remove(i);
    release_owner_watch(owner);
  }
  if (g.idle_requestor) {
    XWindow w = g.idle_requestor;
    g.idle_requestor = 0;
    return w;
  }
  XSetWindowAttributes a = {};
  a.event_mask = PropertyChangeMask;
  return XCreateWindow(g.dpy, g.helper, 0, 0, 1, 1, 0, CopyFromParent, InputOnly, CopyFromParent, CWEventMask, &a);
}

static Bool is_new_value(Display*, XEvent* ev, XPointer arg);

// Deletes a timed-out request's property (deleting a chunk asks for the next); true when it held
// nothing: the empty chunk that ends an incremental answer.
static bool discard_property(XWindow requestor, Atom* type) {
  int format = 0;
  unsigned long count = 0, after = 0;
  unsigned char* data = nullptr;
  *type = 0;
  XGetWindowProperty(g.dpy, requestor, g.a.property, 0, 0, False, AnyPropertyType, type, &format, &count, &after, &data);
  if (data) XFree(data);
  XDeleteProperty(g.dpy, requestor, g.a.property);
  return after == 0;
}

// A SelectionNotify for a request that timed out (reads take their own answers): its owner is alive
// after all. Even a refusal identifies its requestor. Discard its answer, following an
// incremental transfer to its end (pending_value).
static void late_answer(const XSelectionEvent& e) {
  if (e.property && e.property != g.a.property) return;
  i32 i = pending_index(e.requestor);
  if (i < 0 || g.pending[i].incr) return;
  Pending& p = g.pending[i];
  owner_alive(p.owner, p.selection);
  if (!e.property) {
    pending_done((u32)i);
    return;
  }
  // The owner wrote the property before answering: that write's notice, if still queued, is spent.
  XEvent stale;
  while (XCheckIfEvent(g.dpy, &stale, is_new_value, (XPointer)&p.requestor)) {
  }
  Atom type;
  discard_property(p.requestor, &type);
  if (type == g.a.incr) {
    p.incr = true;  // the delete asked for the first chunk
    p.since = time_ns();
  } else {
    pending_done((u32)i);
  }
}

// A new value on a timed-out request's property: its owner is alive. In an incremental answer it is
// the next chunk, deleted at once (asking for the next) until the empty one ends the transfer;
// before that it is the late answer, whose SelectionNotify follows (late_answer).
static bool pending_value(const XPropertyEvent& ev) {
  if (ev.atom != g.a.property || ev.state != PropertyNewValue) return false;
  i32 i = pending_index(ev.window);
  if (i < 0) return false;
  Pending& p = g.pending[i];
  owner_alive(p.owner, p.selection);
  p.since = time_ns();
  Atom type;
  if (p.incr && discard_property(p.requestor, &type)) pending_done((u32)i);
  return true;
}

// Selection traffic handled anywhere (the loop, or while waiting for an answer): requests for the
// app's selections, ownership losses, INCR progress, XFixes notifications, late answers and the
// rest of what a timed-out request brings, hung owners' windows going.
static bool selection_traffic(XEvent& ev) {
  switch (ev.type) {
    case kXSelectionRequest:
      if (ev.xselectionrequest.owner != g.helper) return false;
      selection_request(ev.xselectionrequest);
      incr_expire();
      return true;
    case kXSelectionClear:
      if (ev.xselectionclear.window != g.helper) return false;
      selection_cleared(ev.xselectionclear);
      return true;
    case kXSelectionNotify:
      // Reads wait for their own answers, so one reaching the loop answers a request that timed
      // out: its owner is alive after all.
      late_answer(ev.xselection);
      return true;
    case kXPropertyNotify:
      return pending_value(ev.xproperty) || incr_continue(ev.xproperty);
    case kXDestroyNotify:
      return owner_gone(ev.xdestroywindow.window, ev.xdestroywindow.serial);
    default:
      if (g.xfixes_event && ev.type == g.xfixes_event) {
        // clipboard_write already counted this ownership, including same-window rewrites.
        // A queued notification may even predate our write: use the current server owner.
        if (!g.owned[0].owned || XGetSelectionOwner(g.dpy, g.a.clipboard) != g.helper) g.clip_changes++;
        return true;
      }
      return false;
  }
}

static Bool is_selection_traffic(Display*, XEvent* ev, XPointer) {
  switch (ev->type) {
    case kXSelectionRequest: return ev->xselectionrequest.owner == g.helper;
    case kXSelectionClear: return ev->xselectionclear.window == g.helper;
    // The awaited answer has its own requestor and stays queued.
    case kXSelectionNotify:
      return pending_index(ev->xselection.requestor) >= 0;
    case kXPropertyNotify:
      if (ev->xproperty.atom == g.a.property && ev->xproperty.state == PropertyNewValue)
        return pending_index(ev->xproperty.window) >= 0;
      if (ev->xproperty.state != PropertyDelete) return False;
      for (Incr* t : g.incr)
        if (t->requestor == ev->xproperty.window && t->property == ev->xproperty.atom) return True;
      return False;
    case kXDestroyNotify: return subscription_index(ev->xdestroywindow.window) >= 0;
    default: return False;
  }
}

// Waits up to timeout_ms for an event match accepts, serving the app's own selections meanwhile
// (two apps reading each other's selection must not deadlock). Other events stay queued for the
// loop, in order.
static bool wait_event(XEvent* out, Bool (*match)(Display*, XEvent*, XPointer), XPointer arg, int timeout_ms) {
  u64 deadline = time_ns() + (u64)timeout_ms * 1000000ull;
  struct Wait { Bool (*match)(Display*, XEvent*, XPointer); XPointer arg; } wait{match, arg};
  auto relevant = [](Display* dpy, XEvent* ev, XPointer ptr) -> Bool {
    auto* w = (Wait*)ptr;
    return w->match(dpy, ev, w->arg) || is_selection_traffic(dpy, ev, nullptr);
  };
  for (;;) {
    // One scan: a second Xlib query could buffer traffic missed by the first, leaving
    // the socket empty even though a request can already make progress.
    while (XCheckIfEvent(g.dpy, out, relevant, (XPointer)&wait)) {
      if (match(g.dpy, out, arg)) return true;
      selection_traffic(*out);
    }
    u64 now = time_ns();
    if (now >= deadline) return false;
    XFlush(g.dpy);
    pollfd fd = {ConnectionNumber(g.dpy), POLLIN, 0};
    poll(&fd, 1, (int)((deadline - now) / 1000000) + 1);
  }
}

// ---------------------------------------------------------------------------------------------
// Selections: the requestor side

struct NotifyMatch {
  Atom selection, target;
  XWindow requestor;
};
// The requestor distinguishes late answers, even refusals with no property.
static Bool is_notify(Display*, XEvent* ev, XPointer arg) {
  auto* m = (const NotifyMatch*)arg;
  return ev->type == kXSelectionNotify && ev->xselection.requestor == m->requestor && ev->xselection.selection == m->selection &&
         ev->xselection.target == m->target && (!ev->xselection.property || ev->xselection.property == g.a.property);
}
static Bool is_new_value(Display*, XEvent* ev, XPointer arg) {
  return ev->type == kXPropertyNotify && ev->xproperty.window == *(const XWindow*)arg && ev->xproperty.atom == g.a.property &&
         ev->xproperty.state == PropertyNewValue;
}

// Reads and deletes the requestor's conversion property (format 32 items are longs).
static bool read_property(XWindow requestor, Array<u8>* out, Atom* type, int* format) {
  unsigned long count = 0, after = 0;
  unsigned char* data = nullptr;
  if (XGetWindowProperty(g.dpy, requestor, g.a.property, 0, 0x1FFFFFFF, True, AnyPropertyType, type, format, &count, &after, &data) !=
      Success)
    return false;
  usize unit = *format == 32 ? sizeof(long) : *format == 16 ? sizeof(short) : 1;
  if (data && count) out->append(data, (u32)(count * unit));
  if (data) XFree(data);
  return true;
}

// How an owner answered a conversion request.
enum class Answer : u8 { Data, Refused, TimedOut };

// Asks the owner of selection to convert it to target on the given requestor; the answer
// goes to *out (allocated from a). Waits step_ms() for each step (the answer, each INCR chunk). On
// a time out, *incr tells whether it came in the middle of an incremental answer.
static Answer convert_selection(Atom selection, Atom target, XWindow requestor, Time time, Arena& a, Slice<const u8>* out,
                                Atom* type, bool* incr) {
  *out = {};
  *type = 0;
  *incr = false;
  XDeleteProperty(g.dpy, requestor, g.a.property);
  XConvertSelection(g.dpy, selection, target, g.a.property, requestor, time ? time : CurrentTime);
  g.test_conversions++;
  NotifyMatch m = {selection, target, requestor};
  XEvent ev;
  if (!wait_event(&ev, is_notify, (XPointer)&m, step_ms())) {
    g.test_timeouts++;
    return Answer::TimedOut;
  }
  if (!ev.xselection.property) return Answer::Refused;
  // The owner's property write queued a PropertyNotify before its answer: drop it, or the INCR
  // loop below would take it for the first chunk.
  XEvent stale;
  while (XCheckIfEvent(g.dpy, &stale, is_new_value, (XPointer)&requestor)) {
  }
  Array<u8> bytes;
  int format = 0;
  if (!read_property(requestor, &bytes, type, &format)) return Answer::Refused;
  if (*type == g.a.incr) {
    // Incremental: each deletion (read_property deletes) asks for the next chunk; an empty
    // chunk ends it.
    *incr = true;
    bytes.clear();
    for (;;) {
      if (!wait_event(&ev, is_new_value, (XPointer)&requestor, step_ms())) {
        g.test_timeouts++;
        return Answer::TimedOut;
      }
      Array<u8> chunk;
      if (!read_property(requestor, &chunk, type, &format)) return Answer::Refused;
      if (!chunk.len) break;
      bytes.append(chunk.data, chunk.len);
    }
  }
  u8* p = (u8*)arena_alloc(a, bytes.len + 2, 16);
  if (bytes.len) memcpy(p, bytes.data, bytes.len);
  p[bytes.len] = p[bytes.len + 1] = 0;
  *out = {p, bytes.len};
  return Answer::Data;
}

static Bool is_late_traffic(Display*, XEvent* ev, XPointer) {
  if (ev->type == kXSelectionNotify) return pending_index(ev->xselection.requestor) >= 0;
  if (ev->type == kXDestroyNotify) return subscription_index(ev->xdestroywindow.window) >= 0;
  return ev->type == kXPropertyNotify && ev->xproperty.atom == g.a.property &&
         ev->xproperty.state == PropertyNewValue && pending_index(ev->xproperty.window) >= 0;
}

// A read of a selection someone else owns: conversions one after the other, each into a property
// no timed-out request named. An owner that lets one time out counts as hung (Hung, Pending): the
// read stops there (a read never waits more than step_ms() past the last progress), and later
// reads from that owner fail at once until it shows signs of life, its window goes, the selection
// changes hands or kHungNs pass. Each hung owner costs one step, however many there are and in
// whatever order late answers come.
struct SelectionRead {
  Atom selection;
  Time time;
  Arena& a;
  XWindow owner = 0;
  bool timed_out = false;
  bool owner_changed = false;
  bool watching = false;

  ~SelectionRead() {
    if (watching && g.reading_owner == owner) {
      g.reading_owner = 0;
      release_owner_watch(owner);
    }
  }

  // False when there is nothing to read: no owner, or a hung one.
  bool begin() {
    XEvent ev;
    owner = XGetSelectionOwner(g.dpy, selection);
    // The round trip queues earlier owner traffic, even when the caller retries without pumping.
    while (XCheckIfEvent(g.dpy, &ev, is_late_traffic, nullptr)) selection_traffic(ev);
    if (!owner || owner == g.helper || is_hung(owner, selection)) return false;
    g.reading_serial = NextRequest(g.dpy);
    if (!update_subscription(owner, true)) return false;
    g.reading_owner = owner;
    watching = true;
    return XGetSelectionOwner(g.dpy, selection) == owner;
  }
  Answer convert(Atom target, Slice<const u8>* out, Atom* type) {
    if (timed_out || owner_changed) return Answer::TimedOut;
    owner_changed = g.reading_owner != owner;
    if (owner_changed) return Answer::TimedOut;
    XWindow requestor = take_requestor();
    bool incr = false;
    Answer r = convert_selection(selection, target, requestor, time, a, out, type, &incr);
    owner_changed = g.reading_owner != owner || XGetSelectionOwner(g.dpy, selection) != owner;
    if (owner_changed) {
      XDestroyWindow(g.dpy, requestor);
      return Answer::TimedOut;
    }
    if (r == Answer::TimedOut) {
      timed_out = true;
      request_timed_out(owner, selection, requestor, incr);
    } else {
      release_requestor(requestor);
    }
    return r;
  }
  bool get(Atom target, Slice<const u8>* out, Atom* type) { return convert(target, out, type) == Answer::Data; }
  // The owner's TARGETS. Refused (or not a list of atoms) by some old clients.
  Answer targets(Slice<const Atom>* out) {
    Slice<const u8> b;
    Atom type;
    Answer r = convert(g.a.targets, &b, &type);
    if (r != Answer::Data) return r;
    if (type != XA_ATOM) return Answer::Refused;
    *out = {(const Atom*)b.data, b.len / sizeof(long)};
    return Answer::Data;
  }
};

// The targets of a selection someone else owns; false when it has no owner or does not answer.
static bool query_targets(Atom selection, Time time, Arena& a, Slice<const Atom>* out) {
  SelectionRead r = {selection, time, a};
  return r.begin() && r.targets(out) == Answer::Data;
}

static bool has_target(Slice<const Atom> targets, Atom t) {
  for (Atom x : targets)
    if (x == t) return true;
  return false;
}

static u8 target_formats(Slice<const Atom> t) {
  u8 f = 0;
  if (has_target(t, g.utf8_string) || has_target(t, g.a.text_plain_utf8) || has_target(t, XA_STRING) || has_target(t, g.a.text) ||
      has_target(t, g.a.text_plain))
    f |= FormatText;
  if (has_target(t, g.a.text_html)) f |= FormatHtml;
  if (has_target(t, g.a.image_png) || has_target(t, g.a.image_bmp)) f |= FormatPng;
  if (has_target(t, g.a.uri_list) || has_target(t, g.a.gnome_files)) f |= FormatFiles;
  return f;
}

// Text of a conversion answer as UTF-8 with \n line breaks.
static Str decode_text(Arena& a, Slice<const u8> b, Atom type) {
  Str s = Str((const char*)b.data, b.len);
  if (type == XA_STRING) {
    s = util::latin1_to_utf8(a, s);
  } else if (type == g.a.compound_text) {
    XTextProperty p = {(unsigned char*)b.data, type, 8, b.len};
    char** list = nullptr;
    int count = 0;
    String joined;
    if (Xutf8TextPropertyToTextList(g.dpy, &p, &list, &count) >= 0 && list) {
      for (int i = 0; i < count; i++) joined.append(cstr(list[i]));
      XFreeStringList(list);
    }
    s = Str(util::cstr_dup(a, joined.str()), joined.len());
  }
  return util::normalize_newlines(a, util::sanitize_utf8(a, s));
}

// Reads formats of a selection someone else owns (the clipboard, PRIMARY, a drag's XdndSelection).
// known: the targets on offer when the caller knows them (XDND's type list), else TARGETS asks.
// An owner that refuses TARGETS (old clients) is asked for text blind; one that does not answer
// ends the read (SelectionRead).
static bool read_selection(Atom selection, Time time, Arena& a, TransferData* out, u8 formats, Slice<const Str> custom,
                           Slice<const Atom> known = {}) {
  *out = {};
  SelectionRead r = {selection, time, a};
  if (!r.begin()) return false;
  Slice<const Atom> targets = known;
  bool listed = known.len > 0;
  if (!listed) {
    Answer t = r.targets(&targets);
    if (t == Answer::TimedOut) return false;
    listed = t == Answer::Data;
  }
  bool any = false;
  Slice<const u8> b;
  Atom type;
  if (formats & FormatText) {
    Atom text_targets[] = {g.utf8_string, g.a.text_plain_utf8, XA_STRING, g.a.text, g.a.text_plain};
    for (Atom t : text_targets) {
      if (listed && !has_target(targets, t)) continue;
      Answer got = r.convert(t, &b, &type);
      if (got == Answer::TimedOut) break;
      if (got != Answer::Data) continue;
      out->text = decode_text(a, b, type);
      any |= out->text.len() > 0;
      break;
    }
  }
  if ((formats & FormatHtml) && has_target(targets, g.a.text_html) && r.get(g.a.text_html, &b, &type)) {
    out->html = util::strip_meta_charset(util::html_to_utf8(a, b));
    any |= out->html.len() > 0;
  }
  if (formats & FormatPng) {
    if (has_target(targets, g.a.image_png) && r.get(g.a.image_png, &b, &type)) out->png = b;
    else if (has_target(targets, g.a.image_bmp) && r.get(g.a.image_bmp, &b, &type)) out->png = util::bmp_to_png(a, b);
    any |= out->png.len > 0;
  }
  if (formats & FormatFiles) {
    // gnome-copied-files says whether they were cut (GNOME file managers, and ours); Dolphin marks
    // its cuts with x-kde-cutselection next to the URI list.
    DropEffect effect = DropCopy;
    Slice<const Str> gnome;
    if (has_target(targets, g.a.gnome_files) && r.get(g.a.gnome_files, &b, &type))
      gnome = util::gnome_copied_files_parse(a, Str((const char*)b.data, b.len), &effect);
    if (has_target(targets, g.a.uri_list) && r.get(g.a.uri_list, &b, &type))
      out->files = util::uri_list_paths(a, Str((const char*)b.data, b.len));
    else
      out->files = gnome;
    if (effect != DropMove && has_target(targets, g.a.kde_cut) && r.get(g.a.kde_cut, &b, &type) && util::kde_cut_selection(b))
      effect = DropMove;
    if (out->files.len) out->files_effect = effect;
    any |= out->files.len > 0;
  }
  if (custom.len) {
    CustomData* cd = arena_array<CustomData>(a, custom.len);
    u32 n = 0;
    for (Str name : custom) {
      Atom t = intern(name, true);
      if (!t || !has_target(targets, t) || !r.get(t, &b, &type)) continue;
      cd[n++] = {Str(util::cstr_dup(a, name), name.len()), b};
    }
    out->custom = {cd, n};
    any |= n > 0;
  }
  if (r.owner_changed) {
    *out = {};
    return false;
  }
  return any;
}

// The app's own selection: no round trip.
static bool read_owned(const Owned& o, Arena& a, TransferData* out, u8 formats, Slice<const Str> custom) {
  const TransferData& d = o.data;
  TransferData c = {};
  if (formats & FormatText) c.text = d.text;
  if (formats & FormatHtml) c.html = d.html;
  if (formats & FormatPng) c.png = d.png;
  if (formats & FormatFiles) {
    c.files = d.files;
    c.files_effect = d.files_effect;
  }
  *out = util::transfer_copy(a, c);
  CustomData* found = custom.len ? arena_array<CustomData>(a, custom.len) : nullptr;
  u32 n = 0;
  for (Str name : custom) {
    for (const CustomData& x : d.custom) {
      if (x.type != name) continue;
      auto* bytes = arena_array<u8>(a, max<usize>(x.bytes.len, 1));
      if (x.bytes.len) memcpy(bytes, x.bytes.data, x.bytes.len);
      found[n++] = {Str(util::cstr_dup(a, name), name.len()), {bytes, x.bytes.len}};
      break;
    }
  }
  out->custom = {found, n};
  return c.formats() || n;
}

bool clipboard_write(const TransferData& d, Selection s) {
  if (!ensure_helper()) return false;
  Atom sel = selection_atom(s);
  Owned* o = owned_slot(sel);
  arena_reset(o->arena, 0);
  o->selection = sel;
  o->data = util::transfer_copy(o->arena, d);
  o->time = event_time();
  o->generation = NextRequest(g.dpy);
  XSetSelectionOwner(g.dpy, sel, g.helper, o->time);
  if (XGetSelectionOwner(g.dpy, sel) != g.helper) {
    // Someone took the selection after the last input event: the server refuses older times.
    o->time = server_time();
    o->generation = NextRequest(g.dpy);
    XSetSelectionOwner(g.dpy, sel, g.helper, o->time);
  }
  o->owned = XGetSelectionOwner(g.dpy, sel) == g.helper;
  g.clip_changes++;
  return o->owned;
}

bool clipboard_read(Arena& a, TransferData* out, u8 formats, Slice<const Str> custom, Selection s) {
  *out = {};
  if (!ensure_helper()) return false;
  Atom sel = selection_atom(s);
  Owned* o = owned_slot(sel);
  if (o->owned) return read_owned(*o, a, out, formats, custom);
  return read_selection(sel, g.last_time, a, out, formats, custom);
}

u8 clipboard_formats(Selection s) {
  if (!ensure_helper()) return 0;
  Atom sel = selection_atom(s);
  Owned* o = owned_slot(sel);
  if (o->owned) return o->data.formats();
  ArenaScope scope(scratch());
  Slice<const Atom> targets;
  if (query_targets(sel, g.last_time, scratch(), &targets)) return target_formats(targets);
  return 0;
}

bool clipboard_has(Str type, Selection s) {
  if (!ensure_helper()) return false;
  Atom sel = selection_atom(s);
  Owned* o = owned_slot(sel);
  if (o->owned) {
    for (const CustomData& c : o->data.custom)
      if (c.type == type) return true;
    return false;
  }
  ArenaScope scope(scratch());
  Slice<const Atom> targets;
  Atom t = intern(type, true);
  return t && query_targets(sel, g.last_time, scratch(), &targets) && has_target(targets, t);
}

// XFixes (loaded at run time) reports every change of selection owner, in any app.
static void watch_selections() {
  if (g.xfixes_tried) return;
  g.xfixes_tried = true;
  void* lib = dlopen("libXfixes.so.3", RTLD_NOW | RTLD_LOCAL);
  if (!lib) return;
  using QueryExtension = Bool (*)(Display*, int*, int*);
  using SelectSelectionInput = void (*)(Display*, XWindow, Atom, unsigned long);
  auto query = (QueryExtension)dlsym(lib, "XFixesQueryExtension");
  auto select = (SelectSelectionInput)dlsym(lib, "XFixesSelectSelectionInput");
  int event_base = 0, error_base = 0;
  if (!query || !select || !query(g.dpy, &event_base, &error_base)) return;
  const unsigned long kMask = 7;  // owner set, owner window destroyed, owner client closed
  select(g.dpy, g.helper, g.a.clipboard, kMask);
  g.xfixes_event = event_base;  // XFixesSelectionNotify is the extension's first event
}

u64 clipboard_change_count() {
  if (ensure_helper()) watch_selections();
  return g.clip_changes;
}

// X has no paste-succeeded message: emptying the clipboard is all the cutting app hears (Nautilus
// and Dolphin do the same after pasting their cuts). Any client may clear a selection; the last
// input event's time keeps the server from clearing another app's taken after it.
void clipboard_cut_pasted(u64 change_count) {
  if (!ensure_helper() || g.clip_changes != change_count) return;
  Atom sel = selection_atom(Selection::Clipboard);
  Owned* o = owned_slot(sel);
  XSetSelectionOwner(g.dpy, sel, 0, o && o->owned ? o->time : event_time());
  lose_selection(sel);
  XFlush(g.dpy);
}

// The clipboard manager keeps what the app copied once it exits (freedesktop clipboard manager
// spec): it converts CLIPBOARD_MANAGER to SAVE_TARGETS, asks for each target, then answers.
static void hand_to_clipboard_manager() {
  Owned& o = g.owned[0];
  if (!g.helper || !o.owned) return;
  Atom manager = g.test_clipboard ? g.test_manager : g.a.manager;
  if (!XGetSelectionOwner(g.dpy, manager)) return;
  Atom list[64];
  u32 n = 0;
  Atom all[64];
  u32 count = owned_targets(o, all, IW_COUNT(all));
  for (u32 i = 0; i < count; i++)
    if (all[i] != g.a.targets && all[i] != g.a.multiple && all[i] != g.a.timestamp && all[i] != g.a.save_targets) list[n++] = all[i];
  // The clipboard owner itself asks for persistence. Reads never use this window's property.
  XChangeProperty(g.dpy, g.helper, g.a.property, XA_ATOM, 32, PropModeReplace, (const unsigned char*)list, (int)n);
  XConvertSelection(g.dpy, manager, g.a.save_targets, g.a.property, g.helper, event_time());
  NotifyMatch m = {manager, g.a.save_targets, g.helper};
  XEvent ev;
  wait_event(&ev, is_notify, (XPointer)&m, 3 * step_ms());
}

static void drag_shutdown();
static void xi_shutdown();

void shutdown() {
  drag_shutdown();
  if (g.dpy) hand_to_clipboard_manager();
  xi_shutdown();
}

bool util::test_private_clipboard(bool on) {
  if (on == g.test_clipboard) return true;
  for (Owned& o : g.owned) {
    if (!o.owned) continue;
    XSetSelectionOwner(g.dpy, o.selection, 0, CurrentTime);
    lose_selection(o.selection);
  }
  if (on && !g.test_clipboard_sel) {
    // Named after the helper window, which no other client of the display shares.
    if (!ensure_helper()) return false;
    char name[64];
    snprintf(name, sizeof name, "IW_TEST_CLIPBOARD_%lx", (unsigned long)g.helper);
    g.test_clipboard_sel = XInternAtom(g.dpy, name, False);
    snprintf(name, sizeof name, "IW_TEST_PRIMARY_%lx", (unsigned long)g.helper);
    g.test_primary_sel = XInternAtom(g.dpy, name, False);
    snprintf(name, sizeof name, "IW_TEST_MANAGER_%lx", (unsigned long)g.helper);
    g.test_manager = XInternAtom(g.dpy, name, False);
    snprintf(name, sizeof name, "IW_TEST_XDND_%lx", (unsigned long)g.helper);
    g.test_xdnd_sel = XInternAtom(g.dpy, name, False);
  }
  g.test_clipboard = on;
  return true;
}

bool util::test_clipboard_usable() { return true; }

// ---------------------------------------------------------------------------------------------
// Drag and drop: XDND version 5 target

static DropEffect effect_of_action(Atom a) {
  if (a == g.a.xdnd_move) return DropMove;
  if (a == g.a.xdnd_link) return DropLink;
  return DropCopy;  // copy, ask, private: copy is what every source supports
}

static Atom action_of_effect(DropEffect e) {
  return e == DropMove ? g.a.xdnd_move : e == DropLink ? g.a.xdnd_link : e == DropCopy ? g.a.xdnd_copy : 0;
}

static DropEffect resolve_effect(u8 want, u8 allowed) {
  if (!want) return DropNone;
  u8 both = want & allowed;
  if (both & DropCopy) return DropCopy;
  if (both & DropMove) return DropMove;
  if (both & DropLink) return DropLink;
  return allowed & DropCopy ? DropCopy : allowed & DropMove ? DropMove : allowed & DropLink ? DropLink : DropNone;
}

static void xdnd_send(XWindow to, Atom type, const long* l) {
  XEvent ev = {};
  ev.xclient.type = kXClientMessage;
  ev.xclient.display = g.dpy;
  ev.xclient.window = to;
  ev.xclient.message_type = type;
  ev.xclient.format = 32;
  for (int i = 0; i < 5; i++) ev.xclient.data.l[i] = l[i];
  XSendEvent(g.dpy, to, False, NoEventMask, &ev);
  XFlush(g.dpy);
}

static void dnd_reset(Window* w) {
  w->dnd_source = 0;
  w->dnd_entered = false;
  w->dnd_types.clear();
  w->dnd_x = w->dnd_y = -1;
  w->dnd_answer = DropNone;
}

static u8 dnd_formats(Window* w) { return target_formats(w->dnd_types.slice()); }

static void xdnd_enter(Window* w, const long* l) {
  util::XdndEnter e = util::xdnd_parse_enter(l);
  dnd_reset(w);
  if (e.version < 3) return;  // too old
  w->dnd_source = e.source;
  w->dnd_version = min<u32>(e.version, 5);
  if (e.more_types) {
    Atom type = 0;
    int format = 0;
    unsigned long count = 0, after = 0;
    unsigned char* data = nullptr;
    if (XGetWindowProperty(g.dpy, e.source, g.a.xdnd_type_list, 0, 0x1FFFFFFF, False, XA_ATOM, &type, &format, &count, &after,
                           &data) == Success &&
        data && format == 32)
      for (unsigned long i = 0; i < count; i++) w->dnd_types.push(((Atom*)data)[i]);
    if (data) XFree(data);
  } else {
    for (unsigned long t : e.types)
      if (t) w->dnd_types.push(t);
  }
  w->dnd_formats = dnd_formats(w);
  XWindow child;
  int x = 0, y = 0;
  XTranslateCoordinates(g.dpy, w->xwin, g.root, 0, 0, &x, &y, &child);
  w->dnd_origin = {x, y};
}

static void xdnd_position(Window* w, const long* l) {
  util::XdndPosition p = util::xdnd_parse_position(l);
  if (!w->dnd_source || p.source != w->dnd_source) return;
  if (p.time) g.last_time = p.time;
  XWindow source = w->dnd_source, xwin = w->xwin;  // the handler may close the window or turn drops off
  XWindow root_ret, child;
  int rx, ry, wx, wy;
  unsigned mask = 0;
  XQueryPointer(g.dpy, g.root, &root_ret, &child, &rx, &ry, &wx, &wy, &mask);
  u8 mods = mods_of(mask);
  u8 allowed = (u8)(effect_of_action(p.action) | DropCopy);
  if (!w->dnd_entered || p.x != w->dnd_x || p.y != w->dnd_y || mods != w->dnd_mods || allowed != w->dnd_allowed) {
    EventKind kind = w->dnd_entered ? EventKind::DragOver : EventKind::DragEnter;
    w->dnd_entered = true;
    w->dnd_x = p.x;
    w->dnd_y = p.y;
    w->dnd_mods = mods;
    w->dnd_allowed = allowed;
    w->drop_effect = DropNone;
    V2 pos = {(f32)(p.x - w->dnd_origin.x) / w->scale, (f32)(p.y - w->dnd_origin.y) / w->scale};
    emit(w, {.kind = kind, .mods = mods, .pos = pos, .formats = w->dnd_formats, .effects = allowed});
    // A window that left the drag in its handler refuses the rest of it (the source still hears).
    w->dnd_answer = w->dead || !w->drop_enabled ? DropNone : resolve_effect(w->drop_effect, allowed);
  }
  long st[5];
  util::xdnd_status(st, xwin, w->dnd_answer != DropNone, action_of_effect(w->dnd_answer));
  xdnd_send(source, g.a.xdnd_status, st);
}

static void xdnd_leave(Window* w, const long* l) {
  if (!w->dnd_source || (XWindow)l[0] != w->dnd_source) return;
  bool entered = w->dnd_entered;
  dnd_reset(w);
  if (entered) emit(w, {.kind = EventKind::DragLeave});
}

static void xdnd_drop(Window* w, const long* l) {
  XWindow source = (XWindow)l[0];
  if (!w->dnd_source || source != w->dnd_source) return;
  Time time = (Time)l[2];
  XWindow xwin = w->xwin;  // the handler may destroy the window: the source still hears the outcome
  u8 allowed = w->dnd_allowed;
  DropEffect result = DropNone;
  if (w->dnd_answer != DropNone && ensure_helper()) {
    ArenaScope scope(scratch());
    Str* custom = arena_array<Str>(scratch(), w->drop_custom.len);
    for (u32 i = 0; i < w->drop_custom.len; i++) custom[i] = w->drop_custom[i].str();
    TransferData d;
    Atom sel = g.test_clipboard ? g.test_xdnd_sel : g.a.xdnd_selection;
    Owned* local = owned_slot(sel);
    if (source == g.helper && local->owned && XGetSelectionOwner(g.dpy, sel) == g.helper)
      read_owned(*local, scratch(), &d, FormatAll, {custom, w->drop_custom.len});
    else
      read_selection(sel, time, scratch(), &d, FormatAll, {custom, w->drop_custom.len}, w->dnd_types.slice());
    w->drop_effect = w->dnd_answer;
    V2 pos = {(f32)(w->dnd_x - w->dnd_origin.x) / w->scale, (f32)(w->dnd_y - w->dnd_origin.y) / w->scale};
    emit(w, {.kind = EventKind::Drop, .mods = w->dnd_mods, .pos = pos, .formats = (u8)(w->dnd_formats | d.formats()),
             .effects = allowed, .data = &d});
    result = resolve_effect(w->drop_effect, allowed);  // taken, even if the handler then closed the window
  } else if (w->dnd_entered) {
    emit(w, {.kind = EventKind::DragLeave});
  }
  long fin[5];
  util::xdnd_finished(fin, xwin, result != DropNone, action_of_effect(result));
  xdnd_send(source, g.a.xdnd_finished, fin);
  dnd_reset(w);
}

static bool xdnd_message(Window* w, XClientMessageEvent& m) {
  Atom t = m.message_type;
  if (t == g.a.xdnd_enter) xdnd_enter(w, m.data.l);
  else if (t == g.a.xdnd_position) xdnd_position(w, m.data.l);
  else if (t == g.a.xdnd_leave) xdnd_leave(w, m.data.l);
  else if (t == g.a.xdnd_drop) xdnd_drop(w, m.data.l);
  else return false;
  return true;
}

void window_set_drop_target(Window* w, bool enabled, Slice<const Str> custom) {
  if (w->dead) return;
  w->drop_custom.clear();
  for (Str s : custom) w->drop_custom.push(String(s));
  w->drop_enabled = enabled;
  if (enabled) {
    long version = 5;
    XChangeProperty(g.dpy, w->xwin, g.a.xdnd_aware, XA_ATOM, 32, PropModeReplace, (const unsigned char*)&version, 1);
  } else {
    XDeleteProperty(g.dpy, w->xwin, g.a.xdnd_aware);
    dnd_reset(w);
  }
  XFlush(g.dpy);
}

void window_set_drop_effect(Window* w, DropEffect e) { w->drop_effect = e; }

// ---------------------------------------------------------------------------------------------
// Drag and drop: XDND version 5 source
//
// The helper window is the source: it owns XdndSelection (served like the clipboard) and hears
// XdndStatus and XdndFinished. The window the drag started in grabs the pointer (and the keyboard,
// for Escape); its motion finds the XdndAware window under the pointer. The app's loop keeps
// running throughout, so drops on the app's own windows work as from any other app.

static constexpr u64 kDragReplyNs = 5000000000ull;  // a target that stops answering ends the drag

struct DragStartFrame {
  DragStartFrame* prev = nullptr;
  u64 gen = 0;
  bool finished = false;
  DragResult result;
};

static struct {
  bool active = false;
  u64 generation = 0;  // monotonic per drag_start; never reset by drag_end
  DragStartFrame* starting = nullptr;
  XWindow grab = 0;          // the window the drag started in
  unsigned button_mask = 0;  // physical X button bitmask (buttons 1..3) that drags
  int xi_source = 0;         // 0 = mouse, >0 = initiating pen sourceid
  int xi_grab_device = 0;    // 0 = core XGrabPointer, >0 = XIGrabDevice master deviceid
  int xi_mouse_source = 0;   // >0 = initiating XI2 mouse slave sourceid
  u8 effects = 0;
  bool files = false;
  Fn<void(const DragResult&)> done;
  Array<Atom> types;
  XWindow target = 0, dest = 0;  // the XdndAware window, and where its messages go (its proxy)
  u32 version = 0;
  bool waiting = false;   // a position sent, its status not in yet
  bool pending = false;   // the pointer moved meanwhile: send its position on the status
  i32 x = 0, y = 0;
  Time time = 0;
  u8 mods = 0;
  util::XdndReply status;
  bool released = false;  // the button went up: dropping (or leaving) once the status is in
  bool dropped = false;   // XdndDrop sent: waiting for XdndFinished
  u64 deadline = 0;       // when released: the end of waiting for the target
} drag;

static void xdnd_send_via(XWindow dest, XWindow target, Atom type, const long* l) {
  XEvent ev = {};
  ev.xclient.type = kXClientMessage;
  ev.xclient.display = g.dpy;
  ev.xclient.window = target;
  ev.xclient.message_type = type;
  ev.xclient.format = 32;
  for (int i = 0; i < 5; i++) ev.xclient.data.l[i] = l[i];
  XSendEvent(g.dpy, dest, False, NoEventMask, &ev);
  XFlush(g.dpy);
}

// The first 32-bit item of a window property of type, or 0.
static unsigned long prop_item(XWindow w, Atom prop, Atom type) {
  Atom actual = 0;
  int format = 0;
  unsigned long count = 0, after = 0, v = 0;
  unsigned char* data = nullptr;
  if (XGetWindowProperty(g.dpy, w, prop, 0, 1, False, type, &actual, &format, &count, &after, &data) == Success && data &&
      actual == type && format == 32 && count == 1)
    v = ((unsigned long*)data)[0];
  if (data) XFree(data);
  return v;
}

// The XDND version w supports (0: not a drop target), and where its messages go: its XdndProxy
// when that names itself as the proxy (the spec's check against stale ones).
static u32 xdnd_aware(XWindow w, XWindow* dest) {
  *dest = w;
  XWindow proxy = (XWindow)prop_item(w, g.a.xdnd_proxy, XA_WINDOW);
  if (proxy && (XWindow)prop_item(proxy, g.a.xdnd_proxy, XA_WINDOW) == proxy) *dest = proxy;
  return (u32)prop_item(*dest, g.a.xdnd_aware, XA_ATOM);
}

// The deepest XdndAware window at root coordinates (x, y), through the window manager's frames.
static XWindow drag_target_at(i32 x, i32 y, XWindow* dest, u32* version) {
  XWindow w = g.root;
  for (int depth = 0; depth < 16; depth++) {
    XWindow child = 0;
    int cx = 0, cy = 0;
    if (!XTranslateCoordinates(g.dpy, g.root, w, x, y, &cx, &cy, &child) || !child) return 0;
    w = child;
    if (u32 v = xdnd_aware(w, dest)) {
      *version = v;
      return w;
    }
  }
  return 0;
}

static Atom drag_action() {
  return action_of_effect(util::xdnd_source_effect(drag.mods, drag.effects));
}

static void drag_send_position() {
  if (drag.waiting) {
    drag.pending = true;
    return;
  }
  long l[5];
  util::xdnd_pack_position(l, g.helper, drag.x, drag.y, drag.time, drag_action());
  xdnd_send_via(drag.dest, drag.target, g.a.xdnd_position, l);
  drag.waiting = true;
  drag.pending = false;
}

static void drag_leave_target() {
  if (!drag.target) return;
  long l[5];
  util::xdnd_pack_leave(l, g.helper);
  xdnd_send_via(drag.dest, drag.target, g.a.xdnd_leave, l);
  drag.target = drag.dest = 0;
  drag.waiting = drag.pending = false;
  drag.status = {};
}

enum XiCancelMask : u8 {
  XiCancelTouch = 1 << 0,
  XiCancelPen = 1 << 1,
  XiCancelButtons = 1 << 2,
  XiCancelContacts = XiCancelTouch | XiCancelPen,
  XiCancelAll = XiCancelContacts | XiCancelButtons,
};

static bool xi_has_grab();
static bool xi_grab_device(int deviceid, XWindow xwin, Time time);
static void xi_ungrab_device(int deviceid);
static bool xi_ungrab_active_masters(const Window* w);
static void xi_hover_leave(Window* w, int source, int master, bool all_on_master, u8 mods);
static void xi_cancel(Window* w, int source = 0, int master = 0, u8 mods = 0, u8 mask = XiCancelContacts);

static void drag_post_done(Fn<void(const DragResult&)> done, DragResult r) {
  if (!done) return;
  struct Job {
    Fn<void(const DragResult&)> done;
    DragResult r;
  };
  Job* job = heap_new<Job>();
  job->done = done;
  job->r = r;
  post([job] {
    job->done(job->r);
    heap_delete(job);
  });
}

// The drag is over: the grabs and XdndSelection go, done runs from the loop.
static void drag_end(DragResult r) {
  if (!drag.active) return;
  drag.active = false;
  XWindow grab_win = drag.grab;
  drag.grab = 0;
  if (drag.xi_grab_device) {
    xi_ungrab_device(drag.xi_grab_device);
    drag.xi_grab_device = 0;
  } else {
    XUngrabPointer(g.dpy, CurrentTime);
  }
  XUngrabKeyboard(g.dpy, CurrentTime);
  Owned& o = g.owned[2];
  if (o.owned) {
    XSetSelectionOwner(g.dpy, o.selection, 0, o.time);
    lose_selection(o.selection);
  }
  XDeleteProperty(g.dpy, g.helper, g.a.xdnd_type_list);
  XFlush(g.dpy);
  Fn<void(const DragResult&)> done = drag.done;
  drag.done = {};
  drag.button_mask = 0;
  drag.xi_source = 0;
  drag.xi_mouse_source = 0;
  drag.target = drag.dest = 0;
  drag.types.clear();
  if (Window* gw = find(grab_win)) xi_flush_select(gw);
  drag_post_done(done, r);
}

static void drag_shutdown() {
  if (drag.active) drag_end({});
}

// What the target did. File managers move dropped files themselves: only other data is the app's
// to delete.
static DragResult drag_result(const util::XdndReply& reply) {
  DragResult r;
  if (!reply.accept) return r;
  r.effect = reply.action == g.a.xdnd_move ? DropMove : reply.action == g.a.xdnd_link ? DropLink : DropCopy;
  r.delete_source = r.effect == DropMove && !drag.files;
  return r;
}

// The button went up, and the target's answer to the last position is in.
static void drag_drop_or_leave() {
  if (drag.target && drag.status.accept) {
    long l[5];
    util::xdnd_pack_drop(l, g.helper, drag.time);
    xdnd_send_via(drag.dest, drag.target, g.a.xdnd_drop, l);
    drag.dropped = true;
    drag.deadline = time_ns() + kDragReplyNs;
  } else {
    drag_leave_target();
    drag_end({});
  }
}

static void drag_motion(i32 x, i32 y, unsigned state, Time time) {
  if (time) g.last_time = time;
  drag.x = x;
  drag.y = y;
  drag.time = time ? time : drag.time;
  drag.mods = mods_of(state);
  XWindow dest = 0;
  u32 version = 0;
  XWindow target = drag_target_at(x, y, &dest, &version);
  if (version < 3) target = 0;  // too old to talk to
  if (target != drag.target) {
    drag_leave_target();
    if (target) {
      drag.target = target;
      drag.dest = dest;
      drag.version = min<u32>(version, 5);
      long l[5];
      util::xdnd_pack_enter(l, g.helper, drag.version, drag.types.data, drag.types.len);
      xdnd_send_via(dest, target, g.a.xdnd_enter, l);
    }
  }
  if (drag.target) drag_send_position();
}

static void drag_release(Time time) {
  if (time) {
    g.last_time = time;
    drag.time = time;
  }
  drag.released = true;
  if (drag.target && drag.waiting) {
    drag.deadline = time_ns() + kDragReplyNs;  // the status decides
    return;
  }
  drag_drop_or_leave();
}

// Events while dragging: the grab window's pointer and keys, and the target's answers to the
// helper. True when taken.
static bool drag_traffic(XEvent& ev) {
  if (!drag.active) return false;
  switch (ev.type) {
    case kXMotionNotify:
      if (!drag.released) drag_motion(ev.xmotion.x_root, ev.xmotion.y_root, ev.xmotion.state, ev.xmotion.time);
      return true;
    case kXButtonPress:  // another button cancels, as on Windows
      if (!drag.released) {
        drag_leave_target();
        drag_end({});
      }
      return true;
    case kXButtonRelease:
      if (!drag.released && ev.xbutton.button >= 1 && ev.xbutton.button <= 3) {
        unsigned bit = 1u << (ev.xbutton.button - 1);
        if (drag.button_mask & bit) {
          drag.button_mask &= ~bit;
          if (!drag.button_mask) drag_release(ev.xbutton.time);
        }
      }
      return true;
    case kXKeyPress:
    case kXKeyRelease: {
      KeySym k = XLookupKeysym(&ev.xkey, 0);
      if (ev.type == kXKeyPress && k == XK_Escape && !drag.released) {
        drag_leave_target();
        drag_end({});
      } else if (!drag.released) {
        // Modifiers pressed or released change the suggested action: the state is from before
        // the key, so ask the server.
        XWindow root, child;
        int rx, ry, wx, wy;
        unsigned mask = 0;
        if (XQueryPointer(g.dpy, g.root, &root, &child, &rx, &ry, &wx, &wy, &mask)) {
          u8 mods = mods_of(mask);
          if (mods != drag.mods && drag.target) {
            drag.mods = mods;
            drag_send_position();
          }
        }
      }
      return true;
    }
    case kXClientMessage: {
      if (ev.xclient.window != g.helper) return false;
      Atom t = ev.xclient.message_type;
      if (t == g.a.xdnd_status) {
        util::XdndReply r = util::xdnd_parse_status(ev.xclient.data.l);
        if (r.target != drag.target || drag.dropped) return true;
        drag.status = r;
        drag.waiting = false;
        if (drag.released) drag_drop_or_leave();
        else if (drag.pending) drag_send_position();
        return true;
      }
      if (t == g.a.xdnd_finished) {
        util::XdndReply r = util::xdnd_parse_finished(ev.xclient.data.l, drag.version, drag.status);
        if (r.target != drag.target || !drag.dropped) return true;
        DragResult res = drag_result(r);
        for (DragStartFrame* f = drag.starting; f; f = f->prev) {
          if (f->gen == drag.generation) {
            f->finished = true;
            f->result = res;
            break;
          }
        }
        drag_end(res);
        return true;
      }
      return false;
    }
    default: return false;
  }
}

// A target that stopped answering, or the grab window gone: the drag ends refused.
static void drag_expire() {
  if (!drag.active) return;
  Window* w = find(drag.grab);
  bool gone = !w || w->dead;
  if (gone || (drag.deadline && time_ns() >= drag.deadline)) {
    if (!drag.dropped) drag_leave_target();
    drag_end({});
  }
}

// Milliseconds until drag_expire has something to do (-1: nothing timed).
static int drag_timeout_ms() {
  if (!drag.active || !drag.deadline) return -1;
  u64 now = time_ns();
  return drag.deadline <= now ? 0 : (int)((drag.deadline - now + 999999) / 1000000);
}

static Window::DragSource pick_drag_source(Window* w) {
  auto pen_mask = [](const XiContact& c, MouseButton b) -> unsigned {
    if (b == MouseButton::Left) return c.buttons & 1u;
    if (b == MouseButton::Right) return c.buttons & 6u;
    return 0;
  };
  if (w->drag_source.button != MouseButton::None) {
    if (w->drag_source.xi_source == 0) {
      if (w->buttons & button_bit(w->drag_source.button)) return w->drag_source;
    } else {
      for (const XiContact& c : w->contacts) {
        if (c.source == w->drag_source.xi_source && c.pointer.type == PointerType::Pen) {
          if (unsigned mask = pen_mask(c, w->drag_source.button)) return {c.source, c.master, mask, w->drag_source.button};
        }
      }
    }
  }
  if (w->buttons & button_bit(MouseButton::Left)) return {0, w->mouse_master[(u32)MouseButton::Left], 1u << 0, MouseButton::Left};
  if (w->buttons & button_bit(MouseButton::Right))
    return {0, w->mouse_master[(u32)MouseButton::Right], 1u << 2, MouseButton::Right};
  if (w->buttons & button_bit(MouseButton::Middle))
    return {0, w->mouse_master[(u32)MouseButton::Middle], 1u << 1, MouseButton::Middle};
  for (const XiContact& c : w->contacts) {
    if (c.pointer.type != PointerType::Pen || !c.buttons) continue;
    if (c.buttons & 1u) return {c.source, c.master, 1u, MouseButton::Left};
    if (c.buttons & 6u) return {c.source, c.master, c.buttons & 6u, MouseButton::Right};
  }
  return {};
}

bool drag_start(Window* w, const DragDesc& d, Fn<void(const DragResult&)> done) {
  if (w->dead || !w->xwin || drag.active || !ensure_helper()) return false;
  Window::DragSource src = pick_drag_source(w);
  if (src.button == MouseButton::None || !src.button_mask || !d.effects) return false;
  // The data, as XdndSelection.
  Atom sel = g.test_clipboard ? g.test_xdnd_sel : g.a.xdnd_selection;
  Owned& o = g.owned[2];
  arena_reset(o.arena, 0);
  o.selection = sel;
  o.data = util::transfer_copy(o.arena, d.data);
  o.time = event_time();
  o.generation = NextRequest(g.dpy);
  XSetSelectionOwner(g.dpy, sel, g.helper, o.time);
  o.owned = XGetSelectionOwner(g.dpy, sel) == g.helper;
  if (!o.owned) return false;
  Atom all[64];
  u32 n = owned_targets(o, all, IW_COUNT(all));
  drag.types.clear();
  for (u32 i = 0; i < n; i++)
    if (all[i] != g.a.targets && all[i] != g.a.multiple && all[i] != g.a.timestamp && all[i] != g.a.save_targets)
      drag.types.push(all[i]);
  if (drag.types.len > 3)
    XChangeProperty(g.dpy, g.helper, g.a.xdnd_type_list, XA_ATOM, 32, PropModeReplace, (const unsigned char*)drag.types.data,
                    (int)drag.types.len);
  // The pointer: an active grab replaces the button's implicit one at the same protocol level, so
  // the drag sees every motion and the release wherever they happen.
  XWindow xwin = w->xwin;
  bool grabbed = false;
  int grab_device = 0;
  if (src.xi_master > 0 && xi_has_grab()) {
    grabbed = xi_grab_device(src.xi_master, xwin, o.time);
    if (grabbed) grab_device = src.xi_master;
  } else {
    unsigned mask = ButtonPressMask | ButtonReleaseMask | PointerMotionMask;
    grabbed = XGrabPointer(g.dpy, xwin, False, mask, GrabModeAsync, GrabModeAsync, 0, 0, o.time) == GrabSuccess;
  }
  if (!grabbed) {
    XSetSelectionOwner(g.dpy, sel, 0, o.time);
    lose_selection(sel);
    XDeleteProperty(g.dpy, g.helper, g.a.xdnd_type_list);
    drag.types.clear();
    return false;
  }
  XGrabKeyboard(g.dpy, xwin, False, GrabModeAsync, GrabModeAsync, o.time);  // Escape: best effort
  drag.active = true;
  u64 gen = ++drag.generation;
  drag.grab = xwin;
  drag.button_mask = src.button_mask;
  drag.xi_source = src.xi_source;
  drag.xi_grab_device = grab_device;
  drag.xi_mouse_source = 0;
  drag.effects = d.effects;
  drag.files = d.data.files.len > 0;
  drag.done = {};
  drag.target = drag.dest = 0;
  drag.waiting = drag.pending = drag.released = drag.dropped = false;
  drag.status = {};
  drag.deadline = 0;
  drag.time = o.time;
  // The drag takes the button: settle the initiating mouse button or pen contact, no MouseUp for it.
  if (src.xi_source == 0) {
    u8 bit = button_bit(src.button);
    u32 idx = (u32)src.button;
    if (idx < IW_COUNT(w->mouse_source)) {
      drag.xi_mouse_source = w->mouse_source[idx];
      w->mouse_master[idx] = 0;
      w->mouse_source[idx] = 0;
    }
    w->buttons &= (u8)~bit;
    w->xi_buttons &= (u8)~bit;
  } else {
    for (u32 i = 0; i < w->contacts.len; ++i) {
      if (w->contacts[i].source == src.xi_source && w->contacts[i].pointer.type == PointerType::Pen) {
        w->contacts[i].buttons &= ~src.button_mask;
        if (!w->contacts[i].buttons) w->contacts.remove_swap(i);
        break;
      }
    }
    if (w->pointer_click.source == src.xi_source) w->pointer_click = {};
  }
  w->drag_source = {};
  // Swallowed mid-drag releases would stick any other held mouse buttons or pen contacts (and pin
  // deferred xi_select); cancel them before arming done. Touch contacts still receive XI_TouchEnd.
  DragStartFrame frame{drag.starting, gen, false, {}};
  if (w->buttons || !w->contacts.empty()) {
    drag.starting = &frame;
    xi_cancel(w, 0, 0, 0, XiCancelButtons | XiCancelPen);
    for (DragStartFrame** link = &drag.starting; *link; link = &(*link)->prev) {
      if (*link == &frame) {
        *link = frame.prev;
        break;
      }
    }
  }
  if (frame.finished) {
    drag_post_done(done, frame.result);
    return true;
  }
  if (!drag.active || drag.generation != gen || !window_alive(w, xwin)) {
    if (drag.active && drag.generation == gen) {
      if (!drag.dropped) drag_leave_target();
      drag_end({});
    }
    return false;
  }
  drag.done = done;
  if (!drag.released) {
    XWindow root, child;
    int rx = 0, ry = 0, wx, wy;
    unsigned state = 0;
    XQueryPointer(g.dpy, g.root, &root, &child, &rx, &ry, &wx, &wy, &state);
    drag_motion(rx, ry, state, 0);
  }
  return true;
}

// ---------------------------------------------------------------------------------------------
// Events

static void dialogs_poll(const pollfd* fds, u32 n);
static void settings_refresh();
static void check_decoration_extents(Window* w);
static void request_decoration_extents(Window* w);
static void replay_window_actions(Window* w);

struct NetWmState {
  StateAction maximize = StateAction::Remove;
  bool fullscreen = false;
  bool hidden = false;
};

// A one-axis maximize state satisfies neither of our two-axis requests.
static NetWmState read_net_wm_state(Window* w) {
  Atom type = 0;
  int format = 0;
  bool horz = false, vert = false;
  NetWmState s;
  unsigned long count = 0, after = 0;
  unsigned char* data = nullptr;
  // Read all state atoms from the same property snapshot, even if the WM replaces it.
  if (XGetWindowProperty(g.dpy, w->xwin, g.net_wm_state, 0, 0x1FFFFFFF, False, XA_ATOM,
                         &type, &format, &count, &after, &data) == Success && type == XA_ATOM && format == 32) {
    for (unsigned long i = 0; i < count; ++i) {
      Atom atom = ((const Atom*)data)[i];
      horz |= atom == g.max_horz;
      vert |= atom == g.max_vert;
      s.fullscreen |= atom == g.wm_state_fullscreen;
      s.hidden |= atom == g.wm_state_hidden;
    }
  }
  if (data) XFree(data);
  if (horz && vert) s.maximize = StateAction::Add;
  else s.maximize = horz || vert ? StateAction::None : StateAction::Remove;
  return s;
}

static bool read_wm_iconic(Window* w) {
  Atom type = 0;
  int format = 0;
  unsigned long count = 0, after = 0;
  unsigned char* data = nullptr;
  bool iconic = false;
  if (XGetWindowProperty(g.dpy, w->xwin, g.wm_state, 0, 2, False, g.wm_state, &type, &format, &count, &after, &data) == Success &&
      type == g.wm_state && format == 32 && count >= 1)
    iconic = ((const unsigned long*)data)[0] == IconicState;
  if (data) XFree(data);
  return iconic;
}

static void emit_window_state(Window* w) {
  if (w->dead || !w->shown) return;
  WindowFrame current = window_frame(w);
  if (current == w->emitted_frame) return;
  w->emitted_frame = current;
  emit(w, {.kind = EventKind::WindowState});
}

static void emit_visibility(Window* w) {
  if (w->dead || !w->shown) return;
  bool visible = window_visible(w);
  if (visible == w->emitted_visible) return;
  w->emitted_visible = visible;
  emit(w, {.kind = EventKind::Visibility});
}

static void apply_window_state(Window* w, bool maximized, bool fullscreen, bool hidden, bool wm_iconic) {
  XWindow xwin = w->xwin;
  bool was_minimized = w->minimized;
  w->maximized = maximized;
  w->fullscreen = fullscreen;
  w->net_wm_hidden = hidden;
  w->wm_iconic = wm_iconic;
  w->minimized = w->wm_iconic || w->net_wm_hidden;
  if (w->minimized) w->requests = {};
  if (!was_minimized && w->minimized) {
    if (drag.active && drag.grab == xwin && !drag.dropped) {
      drag_leave_target();
      drag_end({});
    }
    if (window_alive(w, xwin) && w->minimized) {
      if (!drag.active) {
        bool ungrabbed = xi_ungrab_active_masters(w);
        if (w->buttons & ~w->xi_buttons) {
          XUngrabPointer(g.dpy, CurrentTime);
          ungrabbed = true;
        }
        if (ungrabbed) XFlush(g.dpy);
      }
      xi_cancel(w, 0, 0, 0, XiCancelAll);
    }
    if (window_alive(w, xwin) && w->minimized) xi_hover_leave(w, 0, 0, false, 0);
  }
  if (window_alive(w, xwin)) emit_window_state(w);
  if (window_alive(w, xwin)) emit_visibility(w);
}

static void settle_minimize(Window* w, unsigned long serial, bool minimized) {
  StateAction satisfied = minimized ? StateAction::Add : StateAction::Remove;
  if (serial >= w->minimize_serial && w->minimize_in_flight == satisfied) w->minimize_in_flight = StateAction::None;
}

static void refresh_window_state(Window* w, unsigned long serial = 0, bool also_wm_state = false) {
  NetWmState s = read_net_wm_state(w);
  bool max_acked =
      serial >= w->maximize_serial && w->maximize_in_flight != MaximizeAction::None && w->maximize_in_flight == s.maximize;
  bool max_newer = max_acked && w->maximize_origin_serial > w->minimize_serial;
  if (max_acked) {
    w->maximize_in_flight = MaximizeAction::None;
    w->maximize_origin_serial = 0;
  }
  StateAction fs_satisfied = s.fullscreen ? StateAction::Add : StateAction::Remove;
  bool fs_acked =
      serial >= w->fullscreen_serial && w->fullscreen_in_flight != StateAction::None && w->fullscreen_in_flight == fs_satisfied;
  bool fs_newer = fs_acked && w->fullscreen_origin_serial > w->minimize_serial;
  if (fs_acked) {
    w->fullscreen_in_flight = StateAction::None;
    w->fullscreen_origin_serial = 0;
  }
  bool iconic = also_wm_state ? read_wm_iconic(w) : w->wm_iconic;
  bool minimized = s.hidden || iconic;
  settle_minimize(w, serial, minimized);
  if (!minimized && w->minimize_in_flight == StateAction::Add && (max_newer || fs_newer))
    w->minimize_in_flight = StateAction::None;
  apply_window_state(w, s.maximize == StateAction::Add, s.fullscreen, s.hidden, iconic);
}

static void refresh_wm_state(Window* w, unsigned long serial = 0) {
  bool iconic = read_wm_iconic(w);
  settle_minimize(w, serial, w->net_wm_hidden || iconic);
  apply_window_state(w, w->maximized, w->fullscreen, w->net_wm_hidden, iconic);
}

#include "platform/platform_x11_input.inc"

static void handle(XEvent& ev) {
  if (ev.type == GenericEvent) {
    if (xi.opcode && ev.xcookie.extension == xi.opcode && XGetEventData(g.dpy, &ev.xcookie)) {
      xi_dispatch(ev.xcookie.evtype, ev.xcookie.data);
      XFreeEventData(g.dpy, &ev.xcookie);
    }
    return;
  }
  if (g.settings_selection &&
      ((ev.type == kXClientMessage && ev.xclient.window == g.root && ev.xclient.format == 32 &&
        ev.xclient.message_type == g.settings_manager && (Atom)ev.xclient.data.l[1] == g.settings_selection) ||
       (ev.type == kXPropertyNotify && ev.xproperty.window == g.settings_owner && ev.xproperty.atom == g.settings_property))) {
    settings_refresh();
    return;
  }
  if (selection_traffic(ev) || drag_traffic(ev)) return;
  Window* w = find(ev.xany.window);
  // The input method's filter (compose sequences, preedit): not for keys of a window that turned
  // input methods off.
  bool key = ev.type == kXKeyPress || ev.type == kXKeyRelease;
  if (!(key && w && !w->ime_enabled) && XFilterEvent(&ev, 0)) return;
  if (!w) return;
  switch (ev.type) {
    case kXPropertyNotify:
      if (ev.xproperty.atom == g.net_wm_state) refresh_window_state(w, ev.xproperty.serial);
      else if (ev.xproperty.atom == g.wm_state) refresh_wm_state(w, ev.xproperty.serial);
      else if (ev.xproperty.atom == g.frame_extents && w->extents_since && ev.xproperty.serial >= w->extents_since &&
               ev.xproperty.state == PropertyNewValue) {
        if (w->mapped && !w->decoration_unmap) check_decoration_extents(w);
        else w->extents_on_map = true;
      }
      break;
    case kXClientMessage:
      if (ev.xclient.message_type == g.wm_protocols && (Atom)ev.xclient.data.l[0] == g.wm_delete)
        emit(w, {.kind = EventKind::Close});
      else if (w->drop_enabled)
        xdnd_message(w, ev.xclient);
      break;
    case kXConfigureNotify: {
      V2i s = {ev.xconfigure.width, ev.xconfigure.height};
      if (!(s == w->size_px)) {
        w->size_px = s;
        emit(w, {.kind = EventKind::Resize});
        frame(w);  // right away, so a resize never shows stale content
      }
      break;
    }
    case kXExpose:
      if (ev.xexpose.count == 0) {
        emit(w, {.kind = EventKind::Expose});
        if (w->requests.requested) frame(w);
      }
      break;
    case kXMapNotify: {
      XWindow xwin = w->xwin;
      u32 map_gen = ++w->map_gen;
      w->mapped = true;
      if (w->decoration_unmap && ev.xmap.serial > w->decoration_unmap) {
        w->decoration_unmap = 0;
        replay_window_actions(w);
      }
      if (w->extents_on_map) {
        w->extents_on_map = false;
        check_decoration_extents(w);
        if (!window_alive(w, xwin) || w->map_gen != map_gen) break;
      }
      request_decoration_extents(w);
      if (window_alive(w, xwin)) emit_visibility(w);
      break;
    }
    case kXUnmapNotify: {  // minimized: no frames until mapped again
      XWindow xwin = w->xwin;
      u32 map_gen = ++w->map_gen;
      w->mapped = false;
      if (ev.xunmap.serial != w->decoration_unmap) {
        w->requests = {};
        if ((w->decoration_target == TitleBar::Custom || w->extents_since) && ev.xunmap.serial >= w->extents_since) {
          // Start observing the next map, unless a newer hint already started its own observation.
          w->extents_since = ev.xunmap.serial;
          w->extents_on_map = false;
          w->retry_decoration_on_map = false;
        }
      }
      if (drag.active && drag.grab == xwin && !drag.dropped) {
        drag_leave_target();
        drag_end({});
      }
      if (window_alive(w, xwin) && w->map_gen == map_gen) xi_cancel(w, 0, 0, 0, XiCancelAll);
      if (window_alive(w, xwin) && w->map_gen == map_gen) xi_hover_leave(w, 0, 0, false, 0);
      if (window_alive(w, xwin)) emit_visibility(w);
      break;
    }
    case kXVisibilityNotify: {
      bool obscured = ev.xvisibility.state == VisibilityFullyObscured;
      if (obscured == w->obscured) break;
      w->obscured = obscured;
      emit_visibility(w);
      break;
    }
    case kXFocusIn:
      w->focus_gen++;
      w->focused = true;
      im_ensure(w);
      if (w->ic && w->ime_enabled) XSetICFocus(w->ic);
      emit(w, {.kind = EventKind::FocusIn});
      break;
    case kXFocusOut: {
      u32 gen = ++w->focus_gen;
      w->focused = false;
      if (w->ic) XUnsetICFocus(w->ic);
      xi_cancel(w);
      if (w->dead || w->focus_gen != gen) break;
      emit(w, {.kind = EventKind::FocusOut});
      if (!w->dead && w->focus_gen == gen) ime_end(w);
      break;
    }
    case kXEnterNotify:
      if (xi_core_ignored(w, ev.xcrossing.serial)) break;
      w->mouse_inside = true;
      break;
    case kXLeaveNotify:
      if (xi_core_ignored(w, ev.xcrossing.serial)) break;
      if (ev.xcrossing.mode == NotifyGrab) {
        xi_cancel(w, 0, -1, mods_of(ev.xcrossing.state), XiCancelButtons);
        if (w->dead) break;
      }
      w->mouse_inside = false;
      emit(w, {.kind = EventKind::MouseLeave, .mods = mods_of(ev.xcrossing.state), .pos = w->mouse});
      break;
    case kXMotionNotify:
      if (xi_core_ignored(w, ev.xmotion.serial)) break;
      w->mouse = {(f32)ev.xmotion.x / w->scale, (f32)ev.xmotion.y / w->scale};
      emit(w, {.kind = EventKind::MouseMove, .mods = mods_of(ev.xmotion.state), .pos = w->mouse});
      break;
    case kXButtonPress:
    case kXButtonRelease:
      if (xi_core_ignored(w, ev.xbutton.serial)) break;
      button_event(w, ev.xbutton, ev.type == kXButtonPress);
      break;
    case kXKeyPress:
    case kXKeyRelease:
      key_event(w, ev.xkey, ev.type == kXKeyPress);
      break;
    case kXDestroyNotify:
      w->dead = true;
      w->xwin = 0;
      break;
    default: xi_proximity_event(w, ev); break;
  }
}

// CPU backend presents: the canvas wrapped in an XImage without copying.
static void put_image(const X11Native* n, const u32* pixels, i32 stride, i32 x, i32 y, i32 w, i32 h) {
  XImage* img = XCreateImage(g.dpy, g.visual, (unsigned)g.depth, ZPixmap, 0, (char*)pixels, (unsigned)stride,
                             (unsigned)(y + h), 32, stride * 4);
  if (!img) return;
  XPutImage(g.dpy, (XWindow)n->window, g.gc, img, x, y, x, y, (unsigned)w, (unsigned)h);
  img->data = nullptr;  // ours: XDestroyImage would free it
  XDestroyImage(img);
}

// Xlib's default handler exits the process. A failed request (a GPU backend probing GLX configs)
// must fail that call instead: log it and carry on.
static int on_x_error(Display* dpy, XErrorEvent* e) {
  if (dpy == g.dpy && xi.select_serial && e->serial == xi.select_serial && e->request_code == xi.opcode) {
    xi.select_failed = true;
    return 0;
  }
  if (dpy == g.dpy && xi.opcode && e->request_code == xi.opcode &&
      (e->error_code == xi.error_base + XI_BadDevice || e->error_code == xi.error_base + XI_BadEvent))
    return 0;
  // An owner disappeared while its event subscription was changing.
  if (dpy == g.dpy && e->error_code == BadWindow && g.watching && e->resourceid == g.watching) {
    g.watch_failed = true;
    return 0;
  }
  char text[256];
  XGetErrorText(dpy, e->error_code, text, (int)sizeof text);
  log_info("x11: %s (request %d.%d)", text, (int)e->request_code, (int)e->minor_code);
  return 0;
}

// A color as a pixel of the default visual (TrueColor, 24 bits).
static unsigned long x11_pixel(Color c) { return ((unsigned long)c.r << 16) | ((unsigned long)c.g << 8) | c.b; }

// The system theme's portal query and connection (section "System theme" at the end).
static void theme_query_start();
static int theme_fd();
static short theme_events();
static void theme_ready(bool hangup);

static f32 read_scale() {

  f32 dpi = 96;
  if (char* rms = XResourceManagerString(g.dpy)) {
    XrmInitialize();
    XrmDatabase db = XrmGetStringDatabase(rms);
    char* type = nullptr;
    XrmValue v = {};
    if (db && XrmGetResource(db, "Xft.dpi", "Xft.Dpi", &type, &v) && v.addr) {
      f32 d = strtof(v.addr, nullptr);
      if (d >= 48 && d <= 960) dpi = d;
    }
    if (db) XrmDestroyDatabase(db);
  }
  return dpi / 96.0f;
}

bool init() {
  setlocale(LC_CTYPE, "");  // UTF-8 input methods (only the character type category)
  XInitThreads();           // GL drivers may call Xlib from their own threads
  theme_query_start();      // first: the portal answers on a worker meanwhile (it needs no display)
  g.dpy = XOpenDisplay(nullptr);
  if (!g.dpy) return false;
  XSetErrorHandler(on_x_error);
  g.screen = DefaultScreen(g.dpy);
  g.root = RootWindow(g.dpy, g.screen);
  g.visual = DefaultVisual(g.dpy, g.screen);
  g.depth = DefaultDepth(g.dpy, g.screen);
  if (g.visual->red_mask != 0xFF0000 || g.visual->green_mask != 0xFF00 || g.visual->blue_mask != 0xFF)
    log_info("x11: unexpected default visual (masks %lx %lx %lx): colors may be off", g.visual->red_mask,
             g.visual->green_mask, g.visual->blue_mask);
  Bool detectable = False;
  XkbSetDetectableAutoRepeat(g.dpy, True, &detectable);  // repeats arrive as presses without releases
  XSetLocaleModifiers("");
  char* names[] = {(char*)"WM_PROTOCOLS",
                   (char*)"WM_DELETE_WINDOW",
                   (char*)"_NET_WM_NAME",
                   (char*)"UTF8_STRING",
                   (char*)"_NET_WM_PID",
                   (char*)"_GTK_THEME_VARIANT",
                   (char*)"_NET_WM_STATE",
                   (char*)"_NET_WM_STATE_MAXIMIZED_HORZ",
                   (char*)"_NET_WM_STATE_MAXIMIZED_VERT",
                   (char*)"_NET_SUPPORTING_WM_CHECK",
                   (char*)"_NET_SUPPORTED",
                   (char*)"_NET_WM_MOVERESIZE",
                   (char*)"_MOTIF_WM_HINTS",
                   (char*)"_NET_REQUEST_FRAME_EXTENTS",
                   (char*)"_NET_FRAME_EXTENTS",
                   (char*)"WM_CHANGE_STATE",
                   (char*)"WM_STATE",
                   (char*)"_NET_WM_STATE_HIDDEN",
                   (char*)"_NET_WM_STATE_FULLSCREEN",
                   (char*)"_NET_ACTIVE_WINDOW",
                   (char*)"_GTK_SHOW_WINDOW_MENU"};
  Atom atoms[IW_COUNT(names)];
  XInternAtoms(g.dpy, names, (int)IW_COUNT(names), False, atoms);
  g.wm_protocols = atoms[0];
  g.wm_delete = atoms[1];
  g.net_wm_name = atoms[2];
  g.utf8_string = atoms[3];
  g.net_wm_pid = atoms[4];
  g.gtk_theme_variant = atoms[5];
  g.net_wm_state = atoms[6];
  g.max_horz = atoms[7];
  g.max_vert = atoms[8];
  g.wm_check = atoms[9];
  g.net_supported = atoms[10];
  g.move_resize = atoms[11];
  g.motif_hints = atoms[12];
  g.request_extents = atoms[13];
  g.frame_extents = atoms[14];
  g.wm_change_state = atoms[15];
  g.wm_state = atoms[16];
  g.wm_state_hidden = atoms[17];
  g.wm_state_fullscreen = atoms[18];
  g.net_active_window = atoms[19];
  g.gtk_show_window_menu = atoms[20];
  intern_atoms();
  xi_init();
  g.scale = read_scale();
  g.wake_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  pthread_mutex_init(&g.post_lock, nullptr);
  if (g.wake_fd < 0) return false;
  util::record_loop_owner();
  return true;
}

static void set_title(XWindow xw, Str title) {
  ArenaScope scope(scratch());
  char* z = arena_array<char>(scratch(), title.len() + 1);
  if (title.len()) memcpy(z, title.ptr, title.len());
  z[title.len()] = 0;
  XChangeProperty(g.dpy, xw, g.net_wm_name, g.utf8_string, 8, PropModeReplace, (const unsigned char*)z, (int)title.len());
  XStoreName(g.dpy, xw, z);  // window managers without _NET_WM_NAME (Latin-1 only)
}

static bool wm_supports(Atom required, Atom* also = nullptr, bool* has_also = nullptr) {
  if (has_also) *has_also = false;
  // A root capability list can outlive its WM. EWMH's check window must still name itself.
  XWindow wm = prop_item(g.root, g.wm_check, XA_WINDOW);
  if (!wm || wm == g.root || prop_item(wm, g.wm_check, XA_WINDOW) != wm) return false;
  Atom type = 0;
  int format = 0;
  unsigned long count = 0, after = 0;
  unsigned char* data = nullptr;
  bool supported = false;
  if (XGetWindowProperty(g.dpy, g.root, g.net_supported, 0, 0x1FFFFFFF, False, XA_ATOM,
                         &type, &format, &count, &after, &data) == Success && type == XA_ATOM && format == 32)
    for (unsigned long i = 0; i < count; ++i) {
      Atom a = ((const Atom*)data)[i];
      supported |= a == required;
      if (also && has_also) *has_also |= a == *also;
    }
  if (data) XFree(data);
  return supported;
}

static bool wm_supports_custom_bar(bool* extents) { return wm_supports(g.move_resize, &g.request_extents, extents); }

static void request_decoration_extents(Window* w) {
  if (!w->extents_since || !w->mapped || !w->supports_extents_request) return;
  XEvent ev = {};
  ev.xclient.type = kXClientMessage;
  ev.xclient.display = g.dpy;
  ev.xclient.window = w->xwin;
  ev.xclient.message_type = g.request_extents;
  ev.xclient.format = 32;
  XSendEvent(g.dpy, g.root, False, SubstructureRedirectMask | SubstructureNotifyMask, &ev);
  XFlush(g.dpy);
}

static void report_title_bar(Window* w, TitleBar bar) {
  if (w->title_bar == bar) return;
  w->title_bar = bar;
  emit_window_state(w);
}

static void apply_title_bar(Window* w, TitleBar request) {
  bool custom = request == TitleBar::Custom && wm_supports_custom_bar(&w->supports_extents_request);
  TitleBar resolved = custom ? TitleBar::Custom : TitleBar::System;
  if (resolved == w->decoration_target) return;
  w->decoration_target = resolved;
  w->extents_since = NextRequest(g.dpy);
  w->extents_on_map = false;
  if (custom) {
    // Motif format-32 items are longs in Xlib: flags, functions, decorations, input mode, status.
    unsigned long hints[] = {2, 0, 0, 0, 0};
    XChangeProperty(g.dpy, w->xwin, g.motif_hints, g.motif_hints, 32, PropModeReplace,
                    (const unsigned char*)hints, IW_COUNT(hints));
  } else XDeleteProperty(g.dpy, w->xwin, g.motif_hints);
  w->retry_decoration_on_map = w->mapped;
  if (!custom && !w->shown) w->extents_since = 0;
  request_decoration_extents(w);
  XFlush(g.dpy);
  // Do not remove the app's live caption until the WM supplies its replacement.
  if (custom || !w->shown) report_title_bar(w, resolved);
}

static void check_decoration_extents(Window* w) {
  Atom type = 0;
  int format = 0;
  unsigned long count = 0, after = 0;
  unsigned char* data = nullptr;
  bool valid = false, caption = false;
  if (XGetWindowProperty(g.dpy, w->xwin, g.frame_extents, 0, 4, False, XA_CARDINAL, &type, &format, &count, &after, &data) ==
          Success && type == XA_CARDINAL && format == 32 && count == 4 && !after) {
    const unsigned long* sides = (const unsigned long*)data;
    // A uniform WM border is not a caption. Only act on a distinct top decoration.
    caption = sides[2] > max(sides[0], max(sides[1], sides[3]));
    valid = true;
  }
  if (data) XFree(data);
  if (!valid) return;
  TitleBar observed = caption ? TitleBar::System : TitleBar::Custom;
  if (observed == w->decoration_target) {
    w->extents_since = 0;
    report_title_bar(w, observed);
    return;
  }
  if (w->retry_decoration_on_map) {
    w->retry_decoration_on_map = false;
    // The state notification can be queued behind these extents, or the WM can still
    // be processing the last explicit request. Never turn its outstanding REMOVE into ADD.
    NetWmState state = read_net_wm_state(w);
    w->maximize_on_show = w->maximize_in_flight;
    if (w->maximize_on_show == MaximizeAction::None && state.maximize == MaximizeAction::Add)
      w->maximize_on_show = MaximizeAction::Add;
    w->fullscreen_on_show = w->fullscreen_in_flight;
    if (w->fullscreen_on_show == StateAction::None && state.fullscreen) w->fullscreen_on_show = StateAction::Add;
    w->minimize_on_show = w->minimize_in_flight == StateAction::Add ||
                          (w->minimize_in_flight == StateAction::None && (state.hidden || read_wm_iconic(w)));
    w->minimize_in_flight = StateAction::None;
    w->decoration_unmap = NextRequest(g.dpy);
    XUnmapWindow(g.dpy, w->xwin);
    w->extents_since = NextRequest(g.dpy);
    XMapWindow(g.dpy, w->xwin);
    XFlush(g.dpy);
  } else if (caption) {
    // The WM kept its caption even on map. Remove our ignored hint.
    XDeleteProperty(g.dpy, w->xwin, g.motif_hints);
    XFlush(g.dpy);
    w->decoration_target = TitleBar::System;
    w->extents_since = 0;
    report_title_bar(w, TitleBar::System);
  }  // No WM caption after a reverse retry: keep ours until fresh extents confirm one.
}

Window* window_create(const WindowDesc& d, App* app) {
  Window* w = heap_new<Window>();
  w->app = app;
  w->scale = g.scale;
  w->min_size = {d.min_width, d.min_height};
  w->background = d.background;
  i32 pw = (i32)lroundf((f32)d.width * w->scale), ph = (i32)lroundf((f32)d.height * w->scale);
  XSetWindowAttributes a = {};
  a.background_pixel = x11_pixel(d.background);
  a.bit_gravity = NorthWestGravity;  // keep content in place while resizing
  a.event_mask = KeyPressMask | KeyReleaseMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask | EnterWindowMask |
                 LeaveWindowMask | FocusChangeMask | ExposureMask | StructureNotifyMask | VisibilityChangeMask | PropertyChangeMask;
  XWindow xw = XCreateWindow(g.dpy, g.root, 0, 0, (unsigned)pw, (unsigned)ph, 0, g.depth, InputOutput, g.visual,
                             CWBackPixel | CWBitGravity | CWEventMask, &a);
  if (!xw) {
    heap_delete(w);
    return nullptr;
  }
  w->xwin = xw;
  apply_title_bar(w, d.title_bar);
  w->event_mask = a.event_mask;
  xi_select(w);
  w->size_px = {pw, ph};
  XSetWMProtocols(g.dpy, xw, &g.wm_delete, 1);
  set_title(xw, d.title);
  long pid = (long)getpid();
  XChangeProperty(g.dpy, xw, g.net_wm_pid, XA_CARDINAL, 32, PropModeReplace, (const unsigned char*)&pid, 1);
  XClassHint class_hint = {(char*)"inkwell", (char*)"inkwell"};
  XSetClassHint(g.dpy, xw, &class_hint);
  if (d.min_width > 0 || d.min_height > 0) {
    XSizeHints hints = {};
    hints.flags = PMinSize;
    hints.min_width = (int)lroundf((f32)d.min_width * w->scale);
    hints.min_height = (int)lroundf((f32)d.min_height * w->scale);
    XSetWMNormalHints(g.dpy, xw, &hints);
  }
  ime_create_context(w);  // only when the input method is open already (another window had focus)
  if (!g.gc) g.gc = XCreateGC(g.dpy, xw, 0, nullptr);
  w->native = {.display = g.dpy,
               .window = xw,
               .visual = g.visual,
               .visual_id = XVisualIDFromVisual(g.visual),
               .depth = g.depth,
               .screen = g.screen,
               .put_image = put_image};
  w->next = g.windows;
  g.windows = w;
  return w;
}

void window_destroy(Window* w) {
  if (w->dead) return;
  w->dead = true;
  if (w->ic) XDestroyIC(w->ic);
  w->ic = nullptr;
  if (w->xwin) XDestroyWindow(g.dpy, w->xwin);
  w->xwin = 0;
  XFlush(g.dpy);
}

static Bool is_map_notify(Display*, XEvent* ev, XPointer arg) {
  return ev->type == kXMapNotify && ev->xmap.window == (XWindow)(uintptr_t)arg;
}

// X11 cannot hide a mapped window until it has content, so the first frame follows the map as
// closely as possible: the window's background is the app's background color meanwhile.
void window_show(Window* w, ShowTiming* timing) {
  ShowTiming t;
  if (w->dead) {
    if (timing) *timing = t;
    return;
  }
  XWindow xwin = w->xwin;
  (void)system_theme();  // establish the baseline before the first window becomes observable
  w->shown = true;
  XMapWindow(g.dpy, xwin);
  XEvent ev;
  XIfEvent(g.dpy, &ev, is_map_notify, (XPointer)(uintptr_t)xwin);  // drawing before the map is lost
  w->mapped = true;
  w->emitted_frame = window_frame(w);
  w->emitted_visible = window_visible(w);
  request_decoration_extents(w);
  replay_window_actions(w);
  // MapNotify can be behind a session restore's PropertyNotify in the queue.
  refresh_window_state(w, ev.xmap.serial, true);
  // The window manager may have resized the window while mapping it: draw at the final size.
  while (window_alive(w, xwin) && XCheckTypedWindowEvent(g.dpy, xwin, kXConfigureNotify, &ev)) {
    V2i s = {ev.xconfigure.width, ev.xconfigure.height};
    if (!(s == w->size_px)) {
      w->size_px = s;
      emit(w, {.kind = EventKind::Resize});
    }
  }
  if (window_alive(w, xwin)) frame(w);
  t.shown = time_ns();  // the window manager focuses mapped windows: no separate activation
  if (timing) *timing = t;
}

void window_request_frame(Window* w) { w->requests.requested = true; }

void window_request_frame_at(Window* w, u64 t) {
  if (!w->requests.content_at || t < w->requests.content_at) w->requests.content_at = t;
}

u64* util::runtime_wake_slot(Window* w) { return &w->requests.runtime_at; }
void util::posted_wake() {
  u64 one = 1;
  ssize_t n = write(g.wake_fd, &one, sizeof one);
  (void)n;  // a full counter means a wakeup is pending anyway
}

void window_request_wake_at(Window* w, u64 t) {
  if (!w->requests.wake_at || t < w->requests.wake_at) w->requests.wake_at = t;
}

bool window_visible(Window* w) { return w->mapped && !w->minimized && !w->obscured; }

// The X server reports VisibilityNotify at no cost: always followed.
void window_track_occlusion(Window*, bool) {}

V2i window_size_px(Window* w) { return w->size_px; }

// The window manager places windows (WindowDesc::placement is Windows' only).
bool window_placement(Window*, RectI*, bool*) { return false; }
f32 window_scale(Window* w) { return w->scale; }

static XCursor cursor_for(Cursor c) {
  XCursor& slot = g.cursors[(int)c];
  if (slot) return slot;
  if (c == Cursor::Hidden) {
    char zero = 0;
    Pixmap blank = XCreateBitmapFromData(g.dpy, g.root, &zero, 1, 1);
    XColor black = {};
    slot = XCreatePixmapCursor(g.dpy, blank, blank, &black, &black, 0, 0);
    XFreePixmap(g.dpy, blank);
    return slot;
  }
  static const unsigned shapes[(int)Cursor::Count] = {XC_left_ptr,         XC_xterm,           XC_hand2,
                                                      XC_crosshair,        XC_sb_h_double_arrow, XC_sb_v_double_arrow,
                                                      XC_bottom_right_corner, XC_bottom_left_corner, XC_fleur,
                                                      XC_X_cursor,         XC_watch,           XC_left_ptr};
  slot = XCreateFontCursor(g.dpy, shapes[(int)c]);
  return slot;
}

void window_set_cursor(Window* w, Cursor c) {
  if (w->cursor == c || w->dead) return;
  w->cursor = c;
  XDefineCursor(g.dpy, w->xwin, cursor_for(c));
  XFlush(g.dpy);
}

void window_set_title(Window* w, Str title) {
  if (w->dead) return;
  set_title(w->xwin, title);
  if (w->access_title_changed) w->access_title_changed(w->app, title);
  XFlush(g.dpy);
}

void x11_access_watch_title(Window* w, AccessTitleChanged changed) { w->access_title_changed = changed; }

void* window_native(Window* w) { return &w->native; }

// The X11 accessibility bridge uses an accessibility-bus fd, not a native window message.
void window_set_access_handler(Window*, Fn<bool(usize wparam, isize lparam, isize* result)>) {}
// Custom decoration negotiation is independent of hit testing.
void window_set_hit_regions(Window*, Slice<const HitRegion>) {}
WindowFrame window_frame(Window* w) {
  return {
      .title_bar = w->title_bar,
      .maximized = w->maximized && !w->fullscreen,
      .minimized = w->minimized,
      .fullscreen = w->fullscreen,
  };
}

static bool read_minimized(Window* w) { return read_net_wm_state(w).hidden || read_wm_iconic(w); }

static void send_unminimize(Window* w) {
  XMapWindow(g.dpy, w->xwin);
  XEvent ev = {};
  ev.xclient.type = kXClientMessage;
  ev.xclient.display = g.dpy;
  ev.xclient.window = w->xwin;
  ev.xclient.message_type = g.net_active_window;
  ev.xclient.format = 32;
  ev.xclient.data.l[0] = 1;  // application
  XSendEvent(g.dpy, g.root, False, SubstructureRedirectMask | SubstructureNotifyMask, &ev);
  XFlush(g.dpy);
}

static void arm_unminimize(Window* w, unsigned long read_serial) {
  w->minimize_serial = w->minimize_in_flight == StateAction::Remove ? read_serial : NextRequest(g.dpy);
  w->minimize_in_flight = StateAction::Remove;
  send_unminimize(w);
}

static void request_unminimize(Window* w) {
  const unsigned long read_serial = NextRequest(g.dpy);
  if (read_minimized(w)) {
    arm_unminimize(w, read_serial);
    return;
  }
  if (w->minimize_in_flight == StateAction::Add) w->minimize_in_flight = StateAction::None;
  send_unminimize(w);
}

void window_minimize(Window* w) {
  if (w->dead) return;
  if (!w->shown || w->decoration_unmap) {
    w->minimize_on_show = true;
    return;
  }
  const unsigned long read_serial = NextRequest(g.dpy);
  if (w->minimize_in_flight == StateAction::Remove || !read_minimized(w)) {
    w->minimize_serial = w->minimize_in_flight == StateAction::Add ? read_serial : NextRequest(g.dpy);
    w->minimize_in_flight = StateAction::Add;
  }
  XEvent ev = {};
  ev.xclient.type = kXClientMessage;
  ev.xclient.display = g.dpy;
  ev.xclient.window = w->xwin;
  ev.xclient.message_type = g.wm_change_state;
  ev.xclient.format = 32;
  ev.xclient.data.l[0] = IconicState;
  XSendEvent(g.dpy, g.root, False, SubstructureRedirectMask | SubstructureNotifyMask, &ev);
  XFlush(g.dpy);
}

static void request_maximized(Window* w, bool on) {
  if (w->dead) return;
  if (!w->shown || w->decoration_unmap) {
    w->maximize_on_show = on ? MaximizeAction::Add : MaximizeAction::Remove;
    return;
  }
  XEvent ev = {};
  ev.xclient.type = kXClientMessage;
  ev.xclient.display = g.dpy;
  ev.xclient.window = w->xwin;
  ev.xclient.message_type = g.net_wm_state;
  ev.xclient.format = 32;
  ev.xclient.data.l[0] = on ? 1 : 0;  // _NET_WM_STATE_ADD or REMOVE, never toggle
  ev.xclient.data.l[1] = (long)g.max_horz;
  ev.xclient.data.l[2] = (long)g.max_vert;
  ev.xclient.data.l[3] = 1;  // application
  // Only a repeat can be acknowledged between its property read and redundant send.
  // A fresh request or reversal cannot be acknowledged before its own send.
  const MaximizeAction action = on ? MaximizeAction::Add : MaximizeAction::Remove;
  const MaximizeAction contrary = on ? MaximizeAction::Remove : MaximizeAction::Add;
  const unsigned long read_serial = NextRequest(g.dpy);
  NetWmState state = read_net_wm_state(w);
  if (!on) {
    if (state.hidden || read_wm_iconic(w)) {
      arm_unminimize(w, read_serial);
      return;
    }
    if (w->minimize_in_flight == StateAction::Add) {
      w->minimize_in_flight = StateAction::None;
      send_unminimize(w);
      if (state.maximize == MaximizeAction::Remove && w->maximize_in_flight != MaximizeAction::Add) return;
    }
  }
  if (w->maximize_in_flight == contrary || state.maximize != action) {
    if (w->maximize_in_flight == action) {
      w->maximize_serial = read_serial;
    } else {
      const unsigned long send_serial = NextRequest(g.dpy);
      w->maximize_serial = send_serial;
      w->maximize_origin_serial = send_serial;
      w->maximize_in_flight = action;
    }
  }
  XSendEvent(g.dpy, g.root, False, SubstructureRedirectMask | SubstructureNotifyMask, &ev);
  XFlush(g.dpy);
}

static void request_fullscreen(Window* w, bool on) {
  if (w->dead) return;
  if (!w->shown || w->decoration_unmap) {
    w->fullscreen_on_show = on ? StateAction::Add : StateAction::Remove;
    return;
  }
  XEvent ev = {};
  ev.xclient.type = kXClientMessage;
  ev.xclient.display = g.dpy;
  ev.xclient.window = w->xwin;
  ev.xclient.message_type = g.net_wm_state;
  ev.xclient.format = 32;
  ev.xclient.data.l[0] = on ? 1 : 0;  // _NET_WM_STATE_ADD or REMOVE, never toggle
  ev.xclient.data.l[1] = (long)g.wm_state_fullscreen;
  ev.xclient.data.l[3] = 1;  // application
  const StateAction action = on ? StateAction::Add : StateAction::Remove;
  const StateAction contrary = on ? StateAction::Remove : StateAction::Add;
  const unsigned long read_serial = NextRequest(g.dpy);
  if (w->fullscreen_in_flight == contrary || read_net_wm_state(w).fullscreen != on) {
    if (w->fullscreen_in_flight == action) {
      w->fullscreen_serial = read_serial;
    } else {
      const unsigned long send_serial = NextRequest(g.dpy);
      w->fullscreen_serial = send_serial;
      w->fullscreen_origin_serial = send_serial;
      w->fullscreen_in_flight = action;
    }
  }
  XSendEvent(g.dpy, g.root, False, SubstructureRedirectMask | SubstructureNotifyMask, &ev);
  XFlush(g.dpy);
}

static void replay_window_actions(Window* w) {
  MaximizeAction max_action = w->maximize_on_show;
  w->maximize_on_show = MaximizeAction::None;
  StateAction fs_action = w->fullscreen_on_show;
  w->fullscreen_on_show = StateAction::None;
  bool minimize = w->minimize_on_show;
  w->minimize_on_show = false;
  if (max_action != MaximizeAction::None) request_maximized(w, max_action == MaximizeAction::Add);
  if (fs_action != StateAction::None) request_fullscreen(w, fs_action == StateAction::Add);
  if (minimize) window_minimize(w);
}

void window_maximize(Window* w) { request_maximized(w, true); }

void window_restore(Window* w) {
  if (w->dead) return;
  if (!w->shown || w->decoration_unmap) {
    if (w->minimize_on_show) w->minimize_on_show = false;
    else w->maximize_on_show = MaximizeAction::Remove;
    return;
  }
  if (w->minimized) {
    request_unminimize(w);
    return;
  }
  request_maximized(w, false);
}

void window_set_fullscreen(Window* w, bool on) { request_fullscreen(w, on); }

void window_request_close(Window* w) {
  if (w->dead) return;
  post([id = w->xwin] {
    if (Window* live = find(id)) emit(live, {.kind = EventKind::Close});
  });
}

void window_show_system_menu(Window* w, V2 p) {
  if (w->dead || !w->shown || !w->mapped || w->minimized || w->decoration_unmap || drag.active) return;
  // WMs without _GTK_SHOW_WINDOW_MENU in _NET_SUPPORTED have no standard window-menu protocol.
  if (!wm_supports(g.gtk_show_window_menu)) return;
  XWindow xwin = w->xwin;
  int rx = 0, ry = 0;
  XWindow child = 0;
  if (!XTranslateCoordinates(g.dpy, xwin, g.root, (int)lroundf(p.x * w->scale), (int)lroundf(p.y * w->scale), &rx, &ry, &child))
    return;
  // Release any implicit core or XI2 pointer grab from a mouse-down handler so the WM can grab for
  // the menu, and cancel held mouse/pen state so deferred XI2 selection changes can flush.
  xi_ungrab_active_masters(w);
  XUngrabPointer(g.dpy, CurrentTime);
  xi_cancel(w, 0, 0, 0, XiCancelButtons | XiCancelPen);
  if (!window_alive(w, xwin) || !w->shown || !w->mapped || w->minimized || w->decoration_unmap || drag.active) {
    XFlush(g.dpy);
    return;
  }
  XEvent ev = {};
  ev.xclient.type = kXClientMessage;
  ev.xclient.display = g.dpy;
  ev.xclient.window = xwin;
  ev.xclient.message_type = g.gtk_show_window_menu;
  ev.xclient.format = 32;
  ev.xclient.data.l[0] = 0;
  ev.xclient.data.l[1] = rx;
  ev.xclient.data.l[2] = ry;
  XSendEvent(g.dpy, g.root, False, SubstructureRedirectMask | SubstructureNotifyMask, &ev);
  XFlush(g.dpy);
}

void window_set_title_bar(Window* w, TitleBar t) {
  if (w->dead) return;
  if (!w->shown) {
    apply_title_bar(w, t);
    return;
  }
  post([id = w->xwin, request = usize(t)] {
    if (Window* live = find(id)) apply_title_bar(live, TitleBar(request));
  });
}

void quit(i32 code) {
  g.quit = true;
  g.exit_code = code;
}

void post(Fn<void()> task) {
  pthread_mutex_lock(&g.post_lock);
  g.posted.push(task);
  pthread_mutex_unlock(&g.post_lock);
  u64 one = 1;
  ssize_t n = write(g.wake_fd, &one, sizeof one);
  (void)n;  // a full counter means a wakeup is pending anyway
}

// Tasks run outside the lock, so a task may post more (they run on the next pass). A task that
// pumps events does not run tasks recursively, and neither does a loop inside a frame (they run
// once its PostedHold goes).
static void run_posted() {
  static bool active = false;
  if (active) return;
  if (util::posted_holds) {
    util::posted_deferred = true;
    return;
  }
  active = true;
  pthread_mutex_lock(&g.post_lock);
  swap(g.posted, g.running);
  pthread_mutex_unlock(&g.post_lock);
  for (Fn<void()>& task : g.running) task();
  g.running.clear();
  active = false;
}

static void sweep_dead_windows() {
  Window** link = &g.windows;
  while (*link) {
    Window* w = *link;
    if (w->dead) {
      *link = w->next;
      heap_delete(w);
    } else {
      link = &w->next;
    }
  }
}

static void drain_events() {
  while (XPending(g.dpy)) {
    XEvent ev;
    XNextEvent(g.dpy, &ev);
    handle(ev);
  }
  if (g.settings_dirty) settings_refresh();
}

// The descriptors of open file dialogs and of D-Bus calls waiting for their answer (the D-Bus
// connection, helper pipes), after fds[0, n).
static u32 dialog_fds(pollfd* fds, u32 cap);
static void bus_queued();
static AccessBus access_bus{};
struct AccessConnect {
  String address;
  AccessBus result{};
  void (*ready)(AccessBus*);
  int done_fd;
  u32 refs = 2;  // worker and UI each own one; last one closes any unclaimed result
  bool done = false;
  void release() {
    if (__atomic_sub_fetch(&refs, 1u, __ATOMIC_ACQ_REL)) return;
    if (result.conn) {
      result.api->connection_close(result.conn);
      result.api->connection_unref(result.conn);
    }
    close(done_fd);
    heap_delete(this);
  }
};
static AccessConnect* access_connecting = nullptr;
static pollfd access_pollfd() {
  if (access_connecting) return {access_connecting->done_fd, POLLIN, 0};
  if (!access_bus.conn) return {-1, 0, 0};
  short events = POLLIN;
  if (access_bus.api->has_messages_to_send(access_bus.conn)) events |= POLLOUT;
  return {access_bus.fd, events, 0};
}
static void access_ready(short events) {
  if (auto* job = access_connecting) {
    if (!__atomic_load_n(&job->done, __ATOMIC_ACQUIRE)) return;
    access_connecting = nullptr;
    access_bus = job->result;
    job->result.conn = nullptr;
    auto ready = job->ready;
    job->release();
    ready(access_bus.conn ? &access_bus : nullptr);
    return;
  }
  DBusApi* d = access_bus.api;
  if (!access_bus.conn) return;
  if (!(events & (POLLERR | POLLHUP | POLLNVAL)) && d->read_write(access_bus.conn, 0)) {
    while (access_bus.conn) {
      DBusMessage* m = d->pop_message(access_bus.conn);
      if (!m) break;
      access_bus.message(m);
      d->unref(m);
    }
    return;
  }
  auto lost = access_bus.lost;
  x11_access_disconnect();
  lost();
}

i32 run() {
  i32 code = 0;
  for (;;) {
    drain_events();
    run_posted();
    bus_queued();
    sweep_dead_windows();
    if (g.quit) {
      code = g.exit_code;
      break;
    }
    if (!g.windows) break;

    drag_expire();
    u64 now = time_ns();
    for (Window* w = g.windows; w; w = w->next)
      if (w->requests.due(now)) frame(w, now);
    sweep_dead_windows();
    if (g.quit) {
      code = g.exit_code;
      break;
    }

    // Sleep until X events, a post(), a file dialog's or D-Bus answer, a system theme change or the
    // earliest timed frame.
    int timeout = -1;
    now = time_ns();
    for (Window* w = g.windows; w; w = w->next) {
      if (!w->mapped || !w->shown || w->minimized) continue;
      if (w->requests.requested) {
        timeout = 0;
        break;
      }
      if (u64 at = w->requests.next_at()) {
        u64 ms = at <= now ? 0 : (at - now + 999999) / 1000000;
        timeout = timeout < 0 ? (int)min<u64>(ms, 0x7FFFFFFF) : min(timeout, (int)min<u64>(ms, 0x7FFFFFFF));
      }
    }
    if (int d = drag_timeout_ms(); d >= 0) timeout = timeout < 0 ? d : min(timeout, d);
    XFlush(g.dpy);
    if (g.settings_dirty || XPending(g.dpy)) continue;  // events arrived or a nested selection wait handled one
    pollfd fds[4 + 8] = {{ConnectionNumber(g.dpy), POLLIN, 0}, {g.wake_fd, POLLIN, 0},
                         {theme_fd(), theme_events(), 0}, access_pollfd()};
    u32 n = 4 + dialog_fds(fds + 4, IW_COUNT(fds) - 4);
    if (poll(fds, n, timeout) > 0) {
      if (fds[1].revents & POLLIN) {
        u64 count;
        ssize_t r = read(g.wake_fd, &count, sizeof count);
        (void)r;
      }
      if (fds[2].revents) theme_ready((fds[2].revents & (POLLHUP | POLLERR | POLLNVAL)) != 0);
      if (fds[3].revents) access_ready(fds[3].revents);
      dialogs_poll(fds + 4, n - 4);
    }
  }
  shutdown();
  return code;
}

bool pump() {
  if (!g.quit) drain_events();
  if (pollfd p = access_pollfd(); !g.quit && p.fd >= 0 && poll(&p, 1, 0) > 0) access_ready(p.revents);
  drag_expire();
  if (!g.quit && (g.dialogs.len || g.reveals.len)) {
    pollfd fds[8];
    u32 n = dialog_fds(fds, IW_COUNT(fds));
    if (n && poll(fds, n, 0) > 0) dialogs_poll(fds, n);
  }
  if (pollfd t = {theme_fd(), theme_events(), 0}; !g.quit && t.fd >= 0 && poll(&t, 1, 0) > 0)
    theme_ready((t.revents & (POLLHUP | POLLERR | POLLNVAL)) != 0);
  if (!g.quit) run_posted();
  if (!g.quit) bus_queued();
  return !g.quit;
}

// /proc/self/stat field 22: start time in clock ticks since boot (CLOCK_BOOTTIME), so the
// resolution is one tick (10 ms). Launchers that need better pass their own clock (--launch-qpc).
u64 process_start_time_ns() {
  char buf[1024];
  FILE* f = fopen("/proc/self/stat", "rb");
  if (!f) return time_ns();
  usize n = fread(buf, 1, sizeof buf - 1, f);
  fclose(f);
  buf[n] = 0;
  const char* p = strrchr(buf, ')');  // the command name may contain spaces
  if (!p) return time_ns();
  for (int field = 2; field < 22 && *p; p++)
    if (*p == ' ') field++;
  u64 ticks = strtoull(p, nullptr, 10);
  timespec bt;
  clock_gettime(CLOCK_BOOTTIME, &bt);
  u64 boot_now = (u64)bt.tv_sec * 1000000000ull + (u64)bt.tv_nsec;
  u64 start = ticks * (1000000000ull / (u64)sysconf(_SC_CLK_TCK));
  u64 ago = boot_now > start ? boot_now - start : 0;
  u64 t = time_ns();
  return t > ago ? t - ago : 0;
}

MemoryUsage detail::read_memory_usage(PrivateMemoryFields* fields) {
  if (fields) *fields = {};
  MemoryUsage m;
  FILE* f = fopen("/proc/self/status", "rb");
  if (!f) return m;
  char line[256];
  bool rss = false, swap = false;
  while (fgets(line, sizeof line, f)) {
    unsigned long long kb = 0;
    if (sscanf(line, "VmRSS: %llu kB", &kb) == 1) m.working_set = kb * 1024;
    else if (sscanf(line, "RssAnon: %llu kB", &kb) == 1) {
      m.private_working_set = kb * 1024;
      rss = true;
    }
    else if (sscanf(line, "VmHWM: %llu kB", &kb) == 1) m.peak_working_set = kb * 1024;
    else if (sscanf(line, "VmSwap: %llu kB", &kb) == 1) {
      m.private_bytes += kb * 1024;
      swap = true;
    }
  }
  fclose(f);
  m.private_bytes += m.private_working_set;  // resident + swapped private memory (VmData counts reservations)
  if (fields) *fields = PrivateMemoryFields::proc(rss, swap);
  return m;
}

MemoryUsage memory_usage() { return detail::read_memory_usage(nullptr); }

// ---------------------------------------------------------------------------------------------
// D-Bus (libdbus-1 loaded at run time; the private ABI declarations are in x11_dbus.h)

// libdbus's functions in a new DBusApi: null without libdbus. Building messages needs no bus. Any
// thread (the system theme's worker loads its own).
static DBusApi* dbus_load() {
  void* lib = dlopen("libdbus-1.so.3", RTLD_NOW | RTLD_LOCAL);
  if (!lib) return nullptr;
  DBusApi* d = heap_new<DBusApi>();
  struct Sym {
    void* slot;
    const char* name;
  };
  const Sym syms[] = {{&d->error_init, "dbus_error_init"},
                      {&d->error_free, "dbus_error_free"},
                      {&d->bus_get, "dbus_bus_get"},
                      {&d->bus_get_private, "dbus_bus_get_private"},
                      {&d->bus_get_unique_name, "dbus_bus_get_unique_name"},
                      {&d->open_private, "dbus_connection_open_private"},
                      {&d->bus_register, "dbus_bus_register"},
                      {&d->new_method_return, "dbus_message_new_method_return"},
                      {&d->new_error, "dbus_message_new_error"},
                      {&d->new_signal, "dbus_message_new_signal"},
                      {&d->get_interface, "dbus_message_get_interface"},
                      {&d->get_member, "dbus_message_get_member"},
                      {&d->get_signature, "dbus_message_get_signature"},
                      {&d->bus_add_match, "dbus_bus_add_match"},
                      {&d->bus_remove_match, "dbus_bus_remove_match"},
                      {&d->set_exit_on_disconnect, "dbus_connection_set_exit_on_disconnect"},
                      {&d->get_is_connected, "dbus_connection_get_is_connected"},
                      {&d->connection_close, "dbus_connection_close"},
                      {&d->connection_unref, "dbus_connection_unref"},
                      {&d->send, "dbus_connection_send"},
                      {&d->flush, "dbus_connection_flush"},
                      {&d->read_write, "dbus_connection_read_write"},
                      {&d->has_messages_to_send, "dbus_connection_has_messages_to_send"},
                      {&d->pop_message, "dbus_connection_pop_message"},
                      {&d->get_dispatch_status, "dbus_connection_get_dispatch_status"},
                      {&d->get_unix_fd, "dbus_connection_get_unix_fd"},
                      {&d->new_method_call, "dbus_message_new_method_call"},
                      {&d->unref, "dbus_message_unref"},
                      {&d->get_type, "dbus_message_get_type"},
                      {&d->get_sender, "dbus_message_get_sender"},
                      {&d->get_reply_serial, "dbus_message_get_reply_serial"},
                      {&d->is_signal, "dbus_message_is_signal"},
                      {&d->get_path, "dbus_message_get_path"},
                      {&d->get_error_name, "dbus_message_get_error_name"},
                      {&d->iter_init, "dbus_message_iter_init"},
                      {&d->iter_init_append, "dbus_message_iter_init_append"},
                      {&d->iter_append_basic, "dbus_message_iter_append_basic"},
                      {&d->iter_open_container, "dbus_message_iter_open_container"},
                      {&d->iter_close_container, "dbus_message_iter_close_container"},
                      {&d->iter_abandon_container, "dbus_message_iter_abandon_container"},
                      {&d->iter_get_arg_type, "dbus_message_iter_get_arg_type"},
                      {&d->iter_get_basic, "dbus_message_iter_get_basic"},
                      {&d->iter_recurse, "dbus_message_iter_recurse"},
                      {&d->iter_next, "dbus_message_iter_next"}};
  for (const Sym& s : syms) {
    void* f = dlsym(lib, s.name);
    if (!f) {
      heap_delete(d);
      return nullptr;
    }
    memcpy(s.slot, &f, sizeof f);
  }
  d->fd = -1;
  return d;
}

// libdbus's functions, loaded on first use: null without libdbus.
static DBusApi* dbus_lib() {
  if (g.dbus_lib_tried) return g.dbus_lib;
  g.dbus_lib_tried = true;
  g.dbus_lib = dbus_load();
  return g.dbus_lib;
}

static void* access_handshake(void* p) {
  auto* job = (AccessConnect*)p;
  auto& result = job->result;
  DBusApi* d = result.api;
  if (auto* c = d->open_private(job->address.c_str(), nullptr)) {
    d->set_exit_on_disconnect(c, 0);
    if (d->bus_register(c, nullptr) && d->get_unix_fd(c, &result.fd)) result.conn = c;
    else {
      d->connection_close(c);
      d->connection_unref(c);
    }
  }
  __atomic_store_n(&job->done, true, __ATOMIC_RELEASE);
  u64 one = 1;
  while (write(job->done_fd, &one, sizeof one) < 0 && errno == EINTR) {
  }
  job->release();
  return nullptr;
}

bool x11_access_connect(const char* address, void (*ready)(AccessBus*), void (*message)(DBusMessage*), void (*lost)()) {
  if (!address || !*address || access_bus.conn) return false;
  if (access_connecting) return true;
  DBusApi* d = dbus_lib();
  if (!d) return false;
  int fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  if (fd < 0) return false;
  auto* job = heap_new<AccessConnect>();
  job->address.append(cstr(address));
  job->result = {d, nullptr, -1, message, lost};
  job->ready = ready;
  job->done_fd = fd;
  pthread_t thread;
  if (pthread_create(&thread, nullptr, access_handshake, job) != 0) {
    close(fd);
    heap_delete(job);
    return false;
  }
  pthread_detach(thread);
  access_connecting = job;
  return true;
}

void x11_access_disconnect() {
  if (auto* job = access_connecting) {
    access_connecting = nullptr;
    job->release();
  }
  if (!access_bus.conn) return;
  access_bus.api->connection_close(access_bus.conn);
  access_bus.api->connection_unref(access_bus.conn);
  access_bus = {};
}

static bool session_bus_known();
static short portal_events(DBusApi* d);
static void dbus_lost();

// The session bus, connected on first use. Null without libdbus or a session bus.
static DBusApi* dbus() {
  if (g.dbus && g.dbus->conn && !g.dbus->get_is_connected(g.dbus->conn)) dbus_lost();
  if (g.dbus_tried) return g.dbus;
  if (!session_bus_known()) return nullptr;
  g.dbus_tried = true;
  DBusApi* lib = dbus_lib();
  if (!lib) return nullptr;
  DBusError err;
  lib->error_init(&err);
  DBusConnection* conn = lib->bus_get_private(0, &err);  // DBUS_BUS_SESSION
  lib->error_free(&err);
  if (!conn) return nullptr;
  lib->set_exit_on_disconnect(conn, 0);
  int fd = -1;
  if (!lib->get_unix_fd(conn, &fd) || fd < 0) {
    lib->connection_close(conn);
    lib->connection_unref(conn);
    return nullptr;
  }
  DBusApi* d = heap_new<DBusApi>(*lib);
  d->conn = conn;
  d->fd = fd;
  g.dbus = d;
  ++g.dbus_gen;
  return d;
}

// Message building helpers. libdbus aborts the process on a string that is not UTF-8 (or on a null
// pointer), so strings go through util::sanitize_utf8, NUL-terminated in a; empty is "".
struct DBusMsgGuard {
  DBusApi* d = nullptr;
  DBusMessage* m = nullptr;
  DBusMessage* release() {
    DBusMessage* out = m;
    m = nullptr;
    return out;
  }
  ~DBusMsgGuard() {
    if (m) d->unref(m);
  }
};
struct DBusContainer {
  DBusApi* d = nullptr;
  DBusMessageIter* parent = nullptr;
  DBusMessageIter it = {};
  bool open = false;
  bool enter(DBusApi* api, DBusMessageIter* p, int type, const char* sig) {
    if (!api->iter_open_container(p, type, sig, &it)) return false;
    d = api;
    parent = p;
    open = true;
    return true;
  }
  bool close() {
    if (!open) return true;
    open = false;
    return d->iter_close_container(parent, &it) != 0;
  }
  ~DBusContainer() {
    if (open && d && d->iter_abandon_container) d->iter_abandon_container(parent, &it);
  }
};
static const char* dbus_cstr(Arena& a, Str s) { return s.len() ? util::cstr_dup(a, util::sanitize_utf8(a, s)) : ""; }
static bool dbus_string(DBusApi* d, DBusMessageIter* it, Arena& a, Str s) {
  const char* c = dbus_cstr(a, s);
  return d->iter_append_basic(it, kDBusString, &c) != 0;
}
static bool dbus_dict_entry(DBusApi* d, DBusMessageIter* dict, Arena& a, Str key, int type, const char* sig, const void* value) {
  DBusContainer e, v;
  return e.enter(d, dict, kDBusDictEntry, nullptr) && dbus_string(d, &e.it, a, key) && v.enter(d, &e.it, kDBusVariant, sig) &&
         d->iter_append_basic(&v.it, type, value) && v.close() && e.close();
}
static bool dbus_dict_string(DBusApi* d, DBusMessageIter* dict, Arena& a, Str key, Str value) {
  const char* c = dbus_cstr(a, value);
  return dbus_dict_entry(d, dict, a, key, kDBusString, "s", &c);
}

// ---------------------------------------------------------------------------------------------
// File dialogs: the xdg-desktop-portal FileChooser over D-Bus, else zenity, else kdialog. All
// asynchronous: the loop polls the D-Bus connection or the helper's pipe.

struct DialogJob {
  Fn<void(const FileDialogResult&)> done;
  Arena arena;
  FileDialogDesc desc;  // strings copied into arena
  unsigned long parent = 0;
  int stage = 0;  // 0 portal, 1 zenity, 2 kdialog
  // Portal: the call's serial, then the Request object's Response signal.
  bool portal_waiting = false;
  u32 serial = 0;
  String request_path;
  String portal_sender;
  String match;
  // Helper process.
  pid_t pid = -1;
  int fd = -1;
  String out;
};

static bool valid_dbus_object_path(const char* path) {
  if (!path || path[0] != '/') return false;
  if (path[1] == '\0') return true;
  for (const char* p = path; *p; p++) {
    char c = *p;
    if (c == '/') {
      if (p[1] == '/' || p[1] == '\0') return false;
    } else if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) {
      return false;
    }
  }
  return true;
}

static String portal_match_rule(Str path) {
  String rule;
  rule.appendf("type='signal',sender='org.freedesktop.portal.Desktop',interface='org.freedesktop.portal.Request',"
               "member='Response',path='%.*s'",
               (int)path.len(), path.ptr);
  return rule;
}

static void portal_remove_match(DialogJob* job) {
  if (!job->match.len()) return;
  if (g.dbus && g.dbus->conn) {
    DBusError err;
    g.dbus->error_init(&err);
    g.dbus->bus_remove_match(g.dbus->conn, job->match.c_str(), &err);
    g.dbus->error_free(&err);
  }
  job->match.clear();
}

static void portal_clear(DialogJob* job) {
  portal_remove_match(job);
  job->portal_waiting = false;
  job->serial = 0;
  job->request_path.clear();
  job->portal_sender.clear();
}

static void dialog_finish(DialogJob* job, Slice<const Str> paths, i32 filter, Str error) {
  for (u32 i = 0; i < g.dialogs.len; i++)
    if (g.dialogs[i] == job) {
      g.dialogs.remove(i);
      break;
    }
  portal_clear(job);
  FileDialogResult r = {.paths = paths, .filter = filter, .error = error};
  if (job->done) job->done(r);
  arena_destroy(job->arena);
  heap_delete(job);
}

static void dialog_next(DialogJob* job);

// The portal's request object path, known before the call so the match rule is in place first.
static bool portal_request_path(DBusApi* d, DialogJob* job, const char* token) {
  const char* unique = d->bus_get_unique_name(d->conn);  // ":1.42" -> "1_42"
  if (!unique || !*unique || !token || !*token) return false;
  const char* start = *unique == ':' ? unique + 1 : unique;
  if (!*start) return false;
  String path;
  path.append("/org/freedesktop/portal/desktop/request/");
  for (const char* p = start; *p; p++) {
    char c = *p == '.' ? '_' : *p;
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    path.append(c);
  }
  path.append('/');
  for (const char* p = token; *p; p++) {
    char c = *p;
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    path.append(c);
  }
  job->request_path = move(path);
  return true;
}

// The FileChooser call for job (OpenFile or SaveFile, handle_token token), not sent yet. Every
// string the app gave is made valid UTF-8; the folder goes as bytes (a path, not text).
static DBusMessage* portal_message(DBusApi* d, DialogJob* job, const char* token) {
  const FileDialogDesc& desc = job->desc;
  Arena& a = job->arena;
  const char* method = desc.kind == FileDialogKind::Save ? "SaveFile" : "OpenFile";
  DBusMessage* m = d->new_method_call("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                      "org.freedesktop.portal.FileChooser", method);
  if (!m) return nullptr;
  DBusMsgGuard guard{d, m};
  DBusMessageIter args;
  DBusContainer dict;
  d->iter_init_append(m, &args);
  char parent[32] = "";
  if (job->parent) snprintf(parent, sizeof parent, "x11:%lx", job->parent);
  if (!dbus_string(d, &args, a, cstr(parent))) return nullptr;
  if (!dbus_string(d, &args, a, desc.title.len() ? desc.title : desc.kind == FileDialogKind::Save ? Str("Save") : Str("Open")))
    return nullptr;
  if (!dict.enter(d, &args, kDBusArray, "{sv}")) return nullptr;
  if (!dbus_dict_string(d, &dict.it, a, "handle_token", cstr(token))) return nullptr;
  u32 yes = 1;
  if (!dbus_dict_entry(d, &dict.it, a, "modal", kDBusBool, "b", &yes)) return nullptr;
  if (desc.kind == FileDialogKind::Open && desc.multiple && !dbus_dict_entry(d, &dict.it, a, "multiple", kDBusBool, "b", &yes))
    return nullptr;
  if (desc.kind == FileDialogKind::Folder && !dbus_dict_entry(d, &dict.it, a, "directory", kDBusBool, "b", &yes)) return nullptr;
  if (desc.kind == FileDialogKind::Save && desc.name.len() && !dbus_dict_string(d, &dict.it, a, "current_name", desc.name))
    return nullptr;
  if (desc.folder.len()) {
    // current_folder is a null-terminated byte array (ay).
    DBusContainer e, v, bytes;
    if (!e.enter(d, &dict.it, kDBusDictEntry, nullptr) || !dbus_string(d, &e.it, a, "current_folder") ||
        !v.enter(d, &e.it, kDBusVariant, "ay") || !bytes.enter(d, &v.it, kDBusArray, "y"))
      return nullptr;
    for (usize i = 0; i <= desc.folder.len(); i++) {
      u8 c = i < desc.folder.len() ? (u8)desc.folder.ptr[i] : 0;
      if (!d->iter_append_basic(&bytes.it, kDBusByte, &c)) return nullptr;
    }
    if (!bytes.close() || !v.close() || !e.close()) return nullptr;
  }
  if (desc.kind != FileDialogKind::Folder && desc.filters.len) {
    // filters: a(sa(us)), each pattern (0, "*.md"); current_filter: the first (sa(us)).
    for (int pass = 0; pass < 2; pass++) {
      DBusContainer e, v, list;
      if (!e.enter(d, &dict.it, kDBusDictEntry, nullptr) ||
          !dbus_string(d, &e.it, a, pass == 0 ? Str("filters") : Str("current_filter")) ||
          !v.enter(d, &e.it, kDBusVariant, pass == 0 ? "a(sa(us))" : "(sa(us))"))
        return nullptr;
      DBusMessageIter* parent_it = &v.it;
      if (pass == 0) {
        if (!list.enter(d, &v.it, kDBusArray, "(sa(us))")) return nullptr;
        parent_it = &list.it;
      }
      for (u32 f = 0; f < (pass == 0 ? desc.filters.len : 1); f++) {
        DBusContainer item, pats;
        if (!item.enter(d, parent_it, kDBusStruct, nullptr) || !dbus_string(d, &item.it, a, desc.filters[f].name) ||
            !pats.enter(d, &item.it, kDBusArray, "(us)"))
          return nullptr;
        for (Str p : util::filter_patterns(a, desc.filters[f].patterns)) {
          u32 glob = 0;
          DBusContainer pat;
          if (!pat.enter(d, &pats.it, kDBusStruct, nullptr) || !d->iter_append_basic(&pat.it, kDBusUint32, &glob) ||
              !dbus_string(d, &pat.it, a, p) || !pat.close())
            return nullptr;
        }
        if (!pats.close() || !item.close()) return nullptr;
      }
      if (!list.close() || !v.close() || !e.close()) return nullptr;
    }
  }
  if (!dict.close()) return nullptr;
  return guard.release();
}

static bool portal_start(DialogJob* job) {
  DBusApi* d = dbus();
  if (!d || !d->conn || d->fd < 0) return false;
  const u64 gen = g.dbus_gen;
  static u32 counter = 0;
  char token[32];
  snprintf(token, sizeof token, "inkwell%u_%u", (unsigned)getpid(), ++counter);
  if (!portal_request_path(d, job, token)) return false;
  String rule = portal_match_rule(job->request_path.str());
  DBusError err;
  d->error_init(&err);
  d->bus_add_match(d->conn, rule.c_str(), &err);
  bool matched = !err.name;
  d->error_free(&err);
  if (!matched) {
    job->request_path.clear();
    if (g.dbus == d && g.dbus_gen == gen && !d->get_is_connected(d->conn)) dbus_lost();
    return false;
  }
  job->match = move(rule);
  DBusMessage* m = portal_message(d, job, token);
  if (!m) {
    portal_clear(job);
    return false;
  }
  job->serial = 0;
  bool sent = d->send(d->conn, m, &job->serial) != 0 && job->serial != 0;
  d->unref(m);
  if (!sent) {
    if (g.dbus == d && g.dbus_gen == gen && !d->get_is_connected(d->conn)) {
      job->match.clear();
      portal_clear(job);
      dbus_lost();
    } else {
      portal_clear(job);
    }
    return false;
  }
  d->flush(d->conn);
  if (g.dbus != d || g.dbus_gen != gen || !d->get_is_connected(d->conn)) {
    job->match.clear();
    portal_clear(job);
    if (g.dbus == d && g.dbus_gen == gen) dbus_lost();
    return false;
  }
  job->portal_waiting = true;
  return true;
}

// The portal's Response: (u response, a{sv} results), results["uris"] and ["current_filter"].
static void portal_response(DialogJob* job, DBusMessage* m) {
  DBusApi* d = g.dbus;
  if (!d) return;
  DBusMessageIter it;
  u32 response = 2;
  Array<Str> paths;
  i32 filter = -1;
  if (d->iter_init(m, &it) && d->iter_get_arg_type(&it) == kDBusUint32) {
    d->iter_get_basic(&it, &response);
    if (response == 0 && d->iter_next(&it) && d->iter_get_arg_type(&it) == kDBusArray) {
      DBusMessageIter dict;
      d->iter_recurse(&it, &dict);
      for (; d->iter_get_arg_type(&dict) == kDBusDictEntry; d->iter_next(&dict)) {
        DBusMessageIter e, v;
        d->iter_recurse(&dict, &e);
        if (d->iter_get_arg_type(&e) != kDBusString) continue;
        const char* key = nullptr;
        d->iter_get_basic(&e, &key);
        if (!d->iter_next(&e) || d->iter_get_arg_type(&e) != kDBusVariant) continue;
        d->iter_recurse(&e, &v);
        if (key && strcmp(key, "uris") == 0 && d->iter_get_arg_type(&v) == kDBusArray) {
          DBusMessageIter u;
          d->iter_recurse(&v, &u);
          for (; d->iter_get_arg_type(&u) == kDBusString; d->iter_next(&u)) {
            const char* uri = nullptr;
            d->iter_get_basic(&u, &uri);
            Str p = uri ? util::file_uri_path(job->arena, cstr(uri)) : Str();
            if (p.len()) paths.push(p);
          }
        } else if (key && strcmp(key, "current_filter") == 0 && d->iter_get_arg_type(&v) == kDBusStruct) {
          DBusMessageIter s;
          d->iter_recurse(&v, &s);
          const char* name = nullptr;
          if (d->iter_get_arg_type(&s) == kDBusString) d->iter_get_basic(&s, &name);
          for (u32 f = 0; name && f < job->desc.filters.len; f++)
            if (job->desc.filters[f].name == cstr(name)) filter = (i32)f;
        }
      }
    }
  }
  if (response == 0) {
    dialog_finish(job, {paths.data, paths.len}, filter, {});
  } else if (response == 1) {
    dialog_finish(job, {}, -1, {});  // cancelled by the user
  } else {
    portal_clear(job);
    dialog_next(job);  // 2 (or malformed): portal failed, try the helpers
  }
}

static bool helper_start(DialogJob* job, const char* const* argv) {
  int p[2];
  if (pipe2(p, O_CLOEXEC) != 0) return false;
  int flags = fcntl(p[0], F_GETFL, 0);
  if (flags < 0 || fcntl(p[0], F_SETFL, flags | O_NONBLOCK) != 0) {
    close(p[0]);
    close(p[1]);
    return false;
  }
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_adddup2(&fa, p[1], 1);
  pid_t pid = -1;
  int rc = posix_spawnp(&pid, argv[0], &fa, nullptr, (char* const*)argv, environ);
  posix_spawn_file_actions_destroy(&fa);
  close(p[1]);
  if (rc != 0) {
    close(p[0]);
    return false;
  }
  job->pid = pid;
  job->fd = p[0];
  return true;
}

// Starts the next way of showing the dialog; the last gives up with an error.
static void dialog_next(DialogJob* job) {
  for (;;) {
    int stage = job->stage++;
    if (stage == 0 && portal_start(job)) return;
    if (stage == 1 && helper_start(job, util::zenity_argv(job->arena, job->desc))) return;
    if (stage == 2 && helper_start(job, util::kdialog_argv(job->arena, job->desc, job->parent))) return;
    if (stage >= 2) break;
  }
  dialog_finish(job, {}, -1, "no file dialog: neither the xdg-desktop-portal FileChooser nor zenity nor kdialog is available");
}

// The helper exited: its output, or (exit code 1) a cancel; anything else tries the next helper.
static void helper_done(DialogJob* job) {
  if (job->fd >= 0) {
    close(job->fd);
    job->fd = -1;
  }
  int status = 0;
  pid_t w = -1;
  if (job->pid > 0) {
    do {
      w = waitpid(job->pid, &status, 0);
    } while (w < 0 && errno == EINTR);
    job->pid = -1;
  }
  int code = w > 0 && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  if (code == 0) {
    Slice<const Str> paths = util::dialog_output_paths(job->arena, job->out.str());
    dialog_finish(job, paths, -1, {});
  } else if (code == 1) {
    dialog_finish(job, {}, -1, {});
  } else {
    job->out.clear();
    dialog_next(job);  // not runnable (127) or broken: the next one
  }
}

// Whether the loop listens to the session bus: a portal dialog or a ShowItems call is waiting for
// its answer.
static bool bus_waiting() {
  if (!g.dbus || !g.dbus->conn) return false;
  if (g.reveals.len) return true;
  for (DialogJob* job : g.dialogs)
    if (job->portal_waiting) return true;
  return false;
}

static u32 dialog_fds(pollfd* fds, u32 cap) {
  if (!cap) return 0;
  bool bus = bus_waiting() && g.dbus->fd >= 0;
  u32 helper_cap = bus ? cap - 1 : cap;
  u32 n = 0;
  for (DialogJob* job : g.dialogs)
    if (job->fd >= 0 && n < helper_cap) fds[n++] = {job->fd, POLLIN, 0};
  if (bus) fds[n++] = {g.dbus->fd, portal_events(g.dbus), 0};
  return n;
}

static bool open_with(Str target);
static bool reveal_answer(DBusApi* d, DBusMessage* m, int type);

// Tears down a dead session bus connection and falls back every waiting reveal or portal dialog.
static void dbus_lost() {
  DBusApi* d = g.dbus;
  if (!d) return;
  g.dbus = nullptr;
  ++g.dbus_gen;
  g.dbus_tried = false;
  if (d->conn) {
    d->connection_close(d->conn);
    d->connection_unref(d->conn);
  }
  heap_delete(d);

  Array<Reveal> pending_reveals = move(g.reveals);
  Array<DialogJob*> waiting;
  for (DialogJob* job : g.dialogs)
    if (job->portal_waiting) {
      job->portal_waiting = false;
      job->serial = 0;
      job->match.clear();
      job->request_path.clear();
      job->portal_sender.clear();
      waiting.push(job);
    }

  for (Reveal& r : pending_reveals) open_with(r.folder.str());
  for (DialogJob* job : waiting) {
    bool alive = false;
    for (DialogJob* cur : g.dialogs)
      if (cur == job) {
        alive = true;
        break;
      }
    if (!alive) continue;
    dialog_next(job);
  }
}

// Handles what the session bus delivered: replies and portal signals.
static void dbus_dispatch(bool hangup = false, bool invalid = false) {
  DBusApi* d = g.dbus;
  if (!d || !d->conn) return;
  const u64 gen = g.dbus_gen;
  bool read_ok = !invalid && d->read_write(d->conn, 0) != 0;
  auto unref = d->unref;
  while (g.dbus == d && g.dbus_gen == gen && d->conn) {
    DBusMessage* m = d->pop_message(d->conn);
    if (!m) break;
    int type = d->get_type(m);
    if (reveal_answer(d, m, type)) {
      unref(m);
      continue;
    }
    for (DialogJob* job : g.dialogs) {
      if (!job->portal_waiting) continue;
      if (type == kDBusMethodReturn && job->serial && d->get_reply_serial(m) == job->serial) {
        job->serial = 0;
        const char* sender = d->get_sender(m);
        DBusMessageIter it;
        const char* handle = nullptr;
        bool ok = sender && *sender && d->iter_init(m, &it) && d->iter_get_arg_type(&it) == kDBusObjectPath;
        if (ok) {
          d->iter_get_basic(&it, &handle);
          ok = valid_dbus_object_path(handle);
        }
        if (!ok) {
          portal_clear(job);
          dialog_next(job);
          break;
        }
        job->portal_sender.clear();
        job->portal_sender.append(cstr(sender));
        if (job->request_path.str() != cstr(handle)) {
          String next_rule = portal_match_rule(cstr(handle));
          DBusError err;
          d->error_init(&err);
          d->bus_add_match(d->conn, next_rule.c_str(), &err);
          bool matched = !err.name;
          d->error_free(&err);
          if (!matched) {
            portal_clear(job);
            dialog_next(job);
            break;
          }
          portal_remove_match(job);
          job->match = move(next_rule);
          job->request_path.clear();
          job->request_path.append(cstr(handle));
        }
        break;
      }
      if (type == kDBusErrorReply && job->serial && d->get_reply_serial(m) == job->serial) {
        portal_clear(job);
        dialog_next(job);  // no portal (or no FileChooser): the helpers
        break;
      }
      if (type == kDBusSignal && d->is_signal(m, "org.freedesktop.portal.Request", "Response")) {
        const char* path = d->get_path(m);
        const char* sender = d->get_sender(m);
        if (path && sender && *sender && job->portal_sender.len() && job->portal_sender.str() == cstr(sender) &&
            job->request_path.str() == cstr(path)) {
          portal_response(job, m);
          break;
        }
      }
    }
    unref(m);
  }
  if (g.dbus == d && g.dbus_gen == gen && (hangup || invalid || !read_ok || !d->get_is_connected(d->conn))) dbus_lost();
}

// Messages libdbus read during one of its blocking calls (AddMatch) wait in its queue, where
// polling the socket cannot see them: the loop hands them out before it sleeps.
static void bus_queued() {
  if (access_bus.conn && access_bus.api->get_dispatch_status(access_bus.conn) == 0) access_ready(0);
  if (bus_waiting() && (!g.dbus->get_is_connected(g.dbus->conn) || g.dbus->get_dispatch_status(g.dbus->conn) == 0))
    dbus_dispatch();  // DBUS_DISPATCH_DATA_REMAINS, or a disconnect noticed during a blocking call
  if (g.theme_buffered) theme_ready(false);
}

static void dialogs_poll(const pollfd* fds, u32 n) {
  for (u32 i = 0; i < n; i++) {
    short ev = fds[i].revents;
    if (!(ev & (POLLIN | POLLOUT | POLLHUP | POLLERR | POLLNVAL))) continue;
    if (g.dbus && fds[i].fd == g.dbus->fd) {
      dbus_dispatch((ev & (POLLHUP | POLLERR | POLLNVAL)) != 0, (ev & POLLNVAL) != 0);
      return;
    }
    for (DialogJob* job : g.dialogs) {
      if (job->fd != fds[i].fd) continue;
      if (ev & POLLNVAL) {
        helper_done(job);
        return;
      }
      char buf[4096];
      ssize_t k;
      do {
        k = read(job->fd, buf, sizeof buf);
      } while (k < 0 && errno == EINTR);
      if (k > 0) {
        job->out.append(Str(buf, (usize)k));
      } else if (k == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {
        helper_done(job);
        return;
      }
      break;
    }
  }
}

static Str job_str(DialogJob* job, Str s) { return s.len() ? Str(util::cstr_dup(job->arena, s), s.len()) : Str(); }

void file_dialog(const FileDialogDesc& d, Fn<void(const FileDialogResult&)> done) {
  DialogJob* job = heap_new<DialogJob>();
  arena_init(job->arena, 1 << 20);
  job->done = done;
  job->desc = d;
  job->desc.title = job_str(job, d.title);
  job->desc.folder = job_str(job, d.folder);
  job->desc.name = job_str(job, d.name);
  FileFilter* filters = arena_array<FileFilter>(job->arena, d.filters.len);
  for (usize i = 0; i < d.filters.len; i++) filters[i] = {job_str(job, d.filters[i].name), job_str(job, d.filters[i].patterns)};
  job->desc.filters = {filters, d.filters.len};
  job->parent = d.parent && !d.parent->dead ? d.parent->xwin : 0;
  job->desc.parent = nullptr;
  g.dialogs.push(job);
  const char* force = getenv("IW_FILE_DIALOG");  // portal, zenity, kdialog: skip the ones before
  if (force && strcmp(force, "zenity") == 0) job->stage = 1;
  if (force && strcmp(force, "kdialog") == 0) job->stage = 2;
  post([job] { dialog_next(job); });  // from the loop: done never runs inside file_dialog
}

// ---------------------------------------------------------------------------------------------
// Shell

// Starts argv detached (its own session, reaped by init): true when it could be executed.
static bool spawn_detached(const char* const* argv) {
  int p[2];
  if (pipe2(p, O_CLOEXEC) != 0) return false;
  pid_t child = fork();
  if (child < 0) {
    close(p[0]);
    close(p[1]);
    return false;
  }
  if (child == 0) {  // async-signal-safe calls only from here on
    close(p[0]);
    setsid();
    auto report = [&](int e) {
      if (!e) e = EAGAIN;
      ssize_t wr;
      do {
        wr = write(p[1], &e, sizeof e);
      } while (wr < 0 && errno == EINTR);
    };
    pid_t grand = g.test_spawn_fail_grand ? -1 : fork();
    if (grand < 0) {
      report(g.test_spawn_fail_grand ? EAGAIN : errno);
      _exit(127);
    }
    if (grand == 0) {
      execvp(argv[0], (char* const*)argv);
      report(errno);  // tell the parent exec failed
      _exit(127);
    }
    _exit(0);
  }
  close(p[1]);
  pid_t w;
  do {
    w = waitpid(child, nullptr, 0);
  } while (w < 0 && errno == EINTR);
  int e = 0;
  ssize_t r;
  do {
    r = read(p[0], &e, sizeof e);  // nothing (EOF): exec closed the pipe, it ran
  } while (r < 0 && errno == EINTR);
  close(p[0]);
  return r == 0;
}

static bool open_with(Str target) {
  if (g.test_open) return g.test_open(target);
  ArenaScope scope(scratch());
  char* t = util::cstr_dup(scratch(), target);
  const char* xdg[] = {"xdg-open", t, nullptr};
  const char* gio[] = {"gio", "open", t, nullptr};
  return spawn_detached(xdg) || spawn_detached(gio);
}

bool open_url(Str url) { return util::has_url_scheme(url) && open_with(url); }

// The file manager's D-Bus interface selects the file (Nautilus, Dolphin, Nemo, Thunar...). The
// call is not waited for: D-Bus may have to start the file manager first, which can take
// seconds. Its answer comes to the loop (reveal_answer), and only an error answer that is not a
// timeout (no file manager) opens the folder instead.
bool reveal_path(Str path) {
  if (!path.len()) return false;
  String owned_path;
  owned_path.append(path);
  path = owned_path.str();
  isize slash = path.len();
  while (slash > 0 && path[(usize)slash - 1] != '/') slash--;
  Str folder = slash > 1 ? sub(path, 0, (usize)slash - 1) : Str("/");
  if (DBusApi* d = dbus()) {
    const u64 gen = g.dbus_gen;
    ArenaScope scope(scratch());
    DBusMessage* m = d->new_method_call("org.freedesktop.FileManager1", "/org/freedesktop/FileManager1",
                                        "org.freedesktop.FileManager1", "ShowItems");
    if (m) {
      bool sent = false;
      u32 serial = 0;
      {
        DBusMsgGuard guard{d, m};
        DBusMessageIter args;
        DBusContainer uris;
        d->iter_init_append(m, &args);
        bool built = uris.enter(d, &args, kDBusArray, "s") &&
                     dbus_string(d, &uris.it, scratch(), util::file_uri(scratch(), path)) && uris.close() &&
                     dbus_string(d, &args, scratch(), {});
        sent = built && d->send(d->conn, m, &serial) != 0 && serial != 0;
      }
      if (sent) {
        d->flush(d->conn);
        if (g.dbus == d && g.dbus_gen == gen && d->get_is_connected(d->conn)) {
          Reveal& r = g.reveals.emplace();
          r.serial = serial;
          r.folder.append(folder);
          return true;
        }
        if (g.dbus == d && g.dbus_gen == gen) dbus_lost();
      } else if (g.dbus == d && g.dbus_gen == gen && !d->get_is_connected(d->conn)) {
        dbus_lost();
      }
    }
  }
  return open_with(folder);
}

// The answer to a ShowItems call, if m is one. An error other than a timeout means no file manager
// took it (none installed, or it failed to start): the folder opens instead. A timeout means a slow
// one that may still show the file, so nothing more happens.
static bool reveal_answer(DBusApi* d, DBusMessage* m, int type) {
  if (type != kDBusMethodReturn && type != kDBusErrorReply) return false;
  u32 serial = d->get_reply_serial(m);
  for (u32 i = 0; i < g.reveals.len; i++) {
    if (g.reveals[i].serial != serial) continue;
    String folder = move(g.reveals[i].folder);
    g.reveals.remove(i);
    if (type == kDBusErrorReply) {
      const char* name = d->get_error_name(m);
      Str e = name ? cstr(name) : Str();
      bool timeout = e == "org.freedesktop.DBus.Error.NoReply" || e == "org.freedesktop.DBus.Error.Timeout" ||
                     e == "org.freedesktop.DBus.Error.TimedOut";
      if (!timeout) open_with(folder.str());
    }
    return true;
  }
  return false;
}

static Str env_path(Arena& a, const char* name) {
  const char* v = getenv(name);
  if (!v || v[0] != '/') return {};
  usize n = strlen(v);
  while (n > 1 && v[n - 1] == '/') n--;
  return Str(util::cstr_dup(a, Str(v, n)), n);
}

static Str home_join(Arena& a, Str home, const char* rest) {
  String s;
  s.append(home);
  s.append(cstr(rest));
  return Str(util::cstr_dup(a, s.str()), s.len());
}

Str known_folder(Arena& a, Folder f) {
  Str home = env_path(a, "HOME");
  if (!home.len()) return {};
  switch (f) {
    case Folder::Home: return home;
    case Folder::Config: {
      Str v = env_path(a, "XDG_CONFIG_HOME");
      return v.len() ? v : home_join(a, home, "/.config");
    }
    case Folder::Data: {
      Str v = env_path(a, "XDG_DATA_HOME");
      return v.len() ? v : home_join(a, home, "/.local/share");
    }
    case Folder::Cache: {
      Str v = env_path(a, "XDG_CACHE_HOME");
      return v.len() ? v : home_join(a, home, "/.cache");
    }
    case Folder::Temp: {
      Str v = env_path(a, "TMPDIR");
      return v.len() ? v : Str("/tmp");
    }
    case Folder::Documents:
    case Folder::Desktop:
    case Folder::Downloads: {
      const char* key = f == Folder::Documents ? "XDG_DOCUMENTS_DIR" : f == Folder::Desktop ? "XDG_DESKTOP_DIR" : "XDG_DOWNLOAD_DIR";
      const char* fallback = f == Folder::Documents ? "/Documents" : f == Folder::Desktop ? "/Desktop" : "/Downloads";
      Str config = env_path(a, "XDG_CONFIG_HOME");
      Str file_path = home_join(a, config.len() ? config : home_join(a, home, "/.config"), "/user-dirs.dirs");
      Array<u8> file;
      if (file_read(file_path, &file)) {
        Str v = util::xdg_user_dir(a, Str((const char*)file.data, file.len), cstr(key), home);
        if (v.len()) return v;
      }
      return home_join(a, home, fallback);
    }
  }
  return {};
}

// ---------------------------------------------------------------------------------------------
// System theme: the xdg-desktop-portal's Settings over the desktop's files, and window chrome

// How long after init started the portal query system_theme() waits for the answer at most. A warm
// portal answers about 3 ms after the start (WSL2: 2.4 ms at best, 3.1 ms median; dlopen libdbus 1
// to 2 ms, connecting about 1 ms, the round trip under 1 ms), mostly while init itself runs (the
// query starts first) and the app creates its window: an app that asks right after init waits
// about 1 ms, the gallery (it asks 10 ms after) not at all. A later answer (a loaded machine; a
// session bus or portal that starts on demand, 40 to 60 ms) arrives as an EventKind::SystemTheme:
// the window shows the files' theme until then, so it may switch once right after it appears. The
// cap bounds what that case adds to startup.
constexpr u64 kPortalWaitNs = 5 * 1000000ull;
constexpr u64 kPortalWorkerWaitNs = 1000 * 1000000ull;  // the worker's own wait; a later answer comes to the loop
constexpr const char* kPortalOwnerRule =
    "type='signal',sender='org.freedesktop.DBus',path='/org/freedesktop/DBus',interface='org.freedesktop.DBus',"
    "member='NameOwnerChanged',arg0='org.freedesktop.portal.Desktop'";
constexpr const char* kPortalSettingRules[] = {
    "type='signal',sender='org.freedesktop.portal.Desktop',path='/org/freedesktop/portal/desktop',"
    "interface='org.freedesktop.portal.Settings',member='SettingChanged',arg0='org.freedesktop.appearance'",
    "type='signal',sender='org.freedesktop.portal.Desktop',path='/org/freedesktop/portal/desktop',"
    "interface='org.freedesktop.portal.Settings',member='SettingChanged',arg0='org.gnome.desktop.interface'",
};

// The portal query init() starts. A worker loads libdbus, connects to the session bus (a private
// connection: the theme's alone), subscribes to SettingChanged and calls Settings.ReadAll, then
// waits for the answer: everything that blocks stays off the main thread. The worker touches
// nothing but this struct; the loop takes it over once done_fd is readable (theme_query_finish).
struct ThemeQuery {
  pthread_t thread = {};
  int done_fd = -1;        // written by the worker when it is done
  u64 start = 0;           // time_ns when init started it
  DBusApi* bus = nullptr;  // connected (null: no libdbus or no bus)
  u32 serial = 0;          // the ReadAll call, while unanswered
  util::PortalAppearance portal;
  String owner;
};

// One portal setting (namespace, key, the value of its variant) into p.
enum : u8 { kPortalScheme = 1, kPortalContrast = 2, kPortalMotion = 4, kPortalAccent = 8, kPortalAnimations = 16 };

static u8 portal_setting(DBusApi* d, util::PortalAppearance* p, const char* ns, const char* key, DBusMessageIter* v,
                         u8 skip = 0) {
  DBusMessageIter inner;
  if (d->iter_get_arg_type(v) == kDBusVariant) {  // Settings.Read wraps values twice: tolerate it anywhere
    d->iter_recurse(v, &inner);
    v = &inner;
  }
  int type = d->iter_get_arg_type(v);
  if (strcmp(ns, "org.freedesktop.appearance") == 0) {
    u8 field = strcmp(key, "color-scheme") == 0 ? kPortalScheme : strcmp(key, "contrast") == 0 ? kPortalContrast :
               strcmp(key, "reduced-motion") == 0 ? kPortalMotion : 0;
    if (field && !(skip & field) && type == kDBusUint32) {
      u32 x = 0;
      d->iter_get_basic(v, &x);
      (field == kPortalScheme ? p->color_scheme : field == kPortalContrast ? p->contrast : p->reduced_motion) = x;
      return field;
    } else if (!(skip & kPortalAccent) && strcmp(key, "accent-color") == 0 && type == kDBusStruct) {
      DBusMessageIter c;
      d->iter_recurse(v, &c);
      f64 channels[3];
      for (f64& x : channels) {
        if (d->iter_get_arg_type(&c) != kDBusDouble) return 0;
        d->iter_get_basic(&c, &x);
        d->iter_next(&c);
      }
      if (d->iter_get_arg_type(&c) != 0) return 0;  // exactly (ddd)
      // Out-of-range channels unset the portal accent; the resolver then uses the fallback.
      memcpy(p->accent, channels, sizeof channels);
      return kPortalAccent;
    }
  } else if (!(skip & kPortalAnimations) && strcmp(ns, "org.gnome.desktop.interface") == 0 &&
             strcmp(key, "enable-animations") == 0 && type == kDBusBool) {
    u32 on = 0;
    d->iter_get_basic(v, &on);
    p->animations = on ? 1 : 0;
    return kPortalAnimations;
  }
  return 0;
}

static u32 portal_read_all(DBusApi* d, const char* destination) {
  d->signalled_fields = 0;
  DBusMessage* m = d->new_method_call(destination, "/org/freedesktop/portal/desktop", "org.freedesktop.portal.Settings", "ReadAll");
  if (!m) return 0;
  DBusMessageIter args, names;
  d->iter_init_append(m, &args);
  d->iter_open_container(&args, kDBusArray, "s", &names);
  const char* spaces[] = {"org.freedesktop.appearance", "org.gnome.desktop.interface"};
  for (const char*& s : spaces) d->iter_append_basic(&names, kDBusString, &s);
  d->iter_close_container(&args, &names);
  u32 serial = 0;
  if (!d->send(d->conn, m, &serial)) serial = 0;
  d->unref(m);
  return serial;
}

static void portal_lookup_owner(DBusApi* d) {
  DBusMessage* m = d->new_method_call("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "GetNameOwner");
  if (!m) return;
  DBusMessageIter args;
  d->iter_init_append(m, &args);
  const char* name = "org.freedesktop.portal.Desktop";
  d->iter_append_basic(&args, kDBusString, &name);
  if (!d->send(d->conn, m, &d->owner_lookup)) d->owner_lookup = 0;
  d->unref(m);
}

static short portal_events(DBusApi* d) {
  return POLLIN | (d->has_messages_to_send(d->conn) ? POLLOUT : 0);
}

// The worker and the loop consume the same ordered stream: bus name transitions, ReadAll replies
// and the current service's setting changes. Only the matching outstanding reply may set the baseline.
static void portal_settings_message(DBusApi* d, DBusMessage* m, u32* serial, util::PortalAppearance* p, String& owner,
                                    bool* live = nullptr) {
  int type = d->get_type(m);
  Str sender = cstr(d->get_sender(m));
  DBusMessageIter it;
  if (type == kDBusSignal) {
    if (sender == "org.freedesktop.DBus" && d->is_signal(m, "org.freedesktop.DBus", "NameOwnerChanged") &&
        cstr(d->get_path(m)) == "/org/freedesktop/DBus" && d->iter_init(m, &it)) {
      const char* name = nullptr;
      if (d->iter_get_arg_type(&it) != kDBusString) return;
      d->iter_get_basic(&it, &name);
      if (strcmp(name, "org.freedesktop.portal.Desktop") || !d->iter_next(&it) ||
          d->iter_get_arg_type(&it) != kDBusString || !d->iter_next(&it) || d->iter_get_arg_type(&it) != kDBusString) return;
      const char* next = nullptr;
      d->iter_get_basic(&it, &next);
      d->owner_lookup = 0;
      *p = {};
      owner.clear();
      owner.append(cstr(next));
      // Replacing the serial retires even an in-flight reply from a still-connected old owner.
      *serial = *next ? portal_read_all(d, next) : 0;
      return;
    }
    if (!owner.len() || sender != owner.str() || !d->is_signal(m, "org.freedesktop.portal.Settings", "SettingChanged") ||
        cstr(d->get_path(m)) != "/org/freedesktop/portal/desktop" || !d->iter_init(m, &it)) return;
    const char* ns = nullptr;
    const char* key = nullptr;
    if (d->iter_get_arg_type(&it) != kDBusString) return;
    d->iter_get_basic(&it, &ns);
    if (!d->iter_next(&it) || d->iter_get_arg_type(&it) != kDBusString) return;
    d->iter_get_basic(&it, &key);
    if (!d->iter_next(&it) || d->iter_get_arg_type(&it) != kDBusVariant) return;
    DBusMessageIter v;
    d->iter_recurse(&it, &v);
    u8 field = portal_setting(d, p, ns, key, &v);
    if (*serial) d->signalled_fields |= field;
    if (field && live) *live = true;
    return;
  }
  if (type != kDBusMethodReturn && type != kDBusErrorReply) return;
  u32 reply = d->get_reply_serial(m);
  if (d->owner_lookup && reply == d->owner_lookup && sender == "org.freedesktop.DBus") {
    d->owner_lookup = 0;
    if (type == kDBusMethodReturn && d->iter_init(m, &it) && d->iter_get_arg_type(&it) == kDBusString) {
      const char* current = nullptr;
      d->iter_get_basic(&it, &current);
      owner.clear();
      owner.append(cstr(current));
    }
    return;
  }
  if (!*serial || reply != *serial) return;
  if (sender.empty() || (owner.len() && sender != owner.str() && sender != "org.freedesktop.DBus")) return;
  *serial = 0;
  if (!owner.len() && sender[0] == ':') owner.append(sender);
  // a{sa{sv}}: namespace -> key -> value.
  if (type != kDBusMethodReturn || !d->iter_init(m, &it) || d->iter_get_arg_type(&it) != kDBusArray) return;
  DBusMessageIter spaces;
  d->iter_recurse(&it, &spaces);
  for (; d->iter_get_arg_type(&spaces) == kDBusDictEntry; d->iter_next(&spaces)) {
    DBusMessageIter e, keys;
    const char* ns = nullptr;
    d->iter_recurse(&spaces, &e);
    if (d->iter_get_arg_type(&e) != kDBusString) continue;
    d->iter_get_basic(&e, &ns);
    if (!d->iter_next(&e) || d->iter_get_arg_type(&e) != kDBusArray) continue;
    d->iter_recurse(&e, &keys);
    for (; d->iter_get_arg_type(&keys) == kDBusDictEntry; d->iter_next(&keys)) {
      DBusMessageIter k, v;
      const char* key = nullptr;
      d->iter_recurse(&keys, &k);
      if (d->iter_get_arg_type(&k) != kDBusString) continue;
      d->iter_get_basic(&k, &key);
      if (!d->iter_next(&k) || d->iter_get_arg_type(&k) != kDBusVariant) continue;
      d->iter_recurse(&k, &v);
      portal_setting(d, p, ns, key, &v, d->signalled_fields);
    }
  }
}

// A private connection the bus dropped (libdbus may have closed its socket already): closed and
// freed, as libdbus asks of private connections. Any thread.
static void theme_bus_drop(DBusApi* d) {
  d->connection_close(d->conn);
  d->connection_unref(d->conn);
  heap_delete(d);
}

static void* theme_worker(void* arg) {
  ThemeQuery* q = (ThemeQuery*)arg;
  DBusApi* d = dbus_load();
  if (d) {
    DBusError err;
    d->error_init(&err);
    d->conn = d->bus_get_private(0, &err);  // DBUS_BUS_SESSION
    d->error_free(&err);
  }
  if (d && d->conn) {
    d->set_exit_on_disconnect(d->conn, 0);
    d->get_unix_fd(d->conn, &d->fd);
    // The daemon processes this connection in order. Observe ownership transitions first; the
    // initial owner reply precedes broadcasts matched by the subsequent settings subscriptions.
    d->bus_add_match(d->conn, kPortalOwnerRule, nullptr);
    portal_lookup_owner(d);
    for (const char* rule : kPortalSettingRules) d->bus_add_match(d->conn, rule, nullptr);
    q->serial = portal_read_all(d, "org.freedesktop.portal.Desktop");
    bool live = false;
    for (u64 end = time_ns() + kPortalWorkerWaitNs; q->serial && d->get_is_connected(d->conn);) {
      d->read_write(d->conn, 0);
      while (DBusMessage* r = d->pop_message(d->conn)) {
        portal_settings_message(d, r, &q->serial, &q->portal, q->owner, &live);
        d->unref(r);
        if (live) break;  // publish this signal before consuming later messages on the same connection
      }
      u64 now = time_ns();
      if (live || !q->serial || now >= end) break;  // hand a live change to the UI without waiting for ReadAll
      pollfd p = {d->fd, portal_events(d), 0};
      poll(&p, 1, (int)((end - now) / 1000000 + 1));
    }
    if (d->get_is_connected(d->conn)) {
      q->bus = d;
    } else {
      theme_bus_drop(d);  // the bus went away: nothing for the loop to listen to
      q->serial = 0;
      q->portal = {};
      q->owner.clear();
    }
  } else {
    heap_delete(d);
  }
  u64 one = 1;
  ssize_t n = write(q->done_fd, &one, sizeof one);
  (void)n;
  return nullptr;
}

// A session bus to ask, without making libdbus start one (its autolaunch runs dbus-launch).
static bool session_bus_known() {
  const char* address = getenv("DBUS_SESSION_BUS_ADDRESS");
  if (address && *address) return true;
  const char* runtime = getenv("XDG_RUNTIME_DIR");
  if (!runtime || !*runtime) return false;
  char path[512];
  snprintf(path, sizeof path, "%s/bus", runtime);
  return access(path, F_OK) == 0;
}

static void theme_query_start() {
  if (g.theme_query || g.theme_bus || !session_bus_known()) return;
  ThemeQuery* q = heap_new<ThemeQuery>();
  q->start = time_ns();
  q->done_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  if (q->done_fd < 0 || pthread_create(&q->thread, nullptr, theme_worker, q) != 0) {
    if (q->done_fd >= 0) close(q->done_fd);
    heap_delete(q);
    return;
  }
  g.theme_query = q;
}

// The descriptor the loop polls for the theme: the worker's while it runs, then the connection's.
static int theme_fd() { return g.theme_query ? g.theme_query->done_fd : g.theme_bus ? g.theme_bus->fd : -1; }
static short theme_events() { return !g.theme_query && g.theme_bus ? portal_events(g.theme_bus) : POLLIN; }

static SystemTheme resolved_theme() {
  SystemTheme base = g.theme_files;
  i32 dark = g.process_dark >= 0 ? g.process_dark : g.settings_dark;
  if (dark >= 0) base.dark = base.shell_dark = dark == 1;
  return util::theme_from_portal(g.portal, base);
}

static void theme_enqueue() {
  if (!g.theme_read) return;  // the first system_theme() computes it
  SystemTheme t = resolved_theme();
  if (!(t == (g.pending_themes.len ? g.pending_themes[g.pending_themes.len - 1] : g.theme))) g.pending_themes.push(t);
}

static void theme_publish() {
  if (g.theme_notifying || !g.pending_themes.len) return;
  g.theme_notifying = true;
  for (u32 next = 0; next < g.pending_themes.len; ++next) {
    g.theme = g.pending_themes[next];
    // User callbacks can pump a second change or destroy windows. Keep the published getter
    // stable through this round and resolve each live window immediately before its callback.
    g.theme_targets.clear();
    for (Window* w = g.windows; w; w = w->next)
      if (w->shown && !w->dead) g.theme_targets.push(w->xwin);
    for (XWindow id : g.theme_targets)
      if (Window* w = find(id)) emit(w, {.kind = EventKind::SystemTheme});
  }
  g.pending_themes.clear();
  g.theme_notifying = false;
}

static void theme_update() {
  theme_enqueue();
  theme_publish();
}

static void settings_refresh() {
  unsigned char* bytes = nullptr;
  unsigned long count = 0, after = 0;
  Atom type = 0;
  int format = 0;
  {
    // Keep ownership, subscription and snapshot coherent. Do not parse or call the app under the grab.
    SelectionPublication publication;
    g.settings_dirty = false;
    XWindow owner = XGetSelectionOwner(g.dpy, g.settings_selection);
    if (owner != g.settings_owner) {
      XWindow old = g.settings_owner;
      g.settings_owner = owner;
      if (old) update_subscription_locked(old, is_known_owner(old));
      if (owner && !update_subscription_locked(owner, is_known_owner(owner))) {
        g.settings_owner = 0;
        // An earlier generation of this XID can still have a DestroyNotify in our queue.
        g.settings_dirty = requestor_destroy_queued(owner);
      }
    }
    if (g.settings_owner)
      XGetWindowProperty(g.dpy, g.settings_owner, g.settings_property, 0, 262144, False, g.settings_property,
                         &type, &format, &count, &after, &bytes);  // bounded to one MiB
  }
  g.settings_dark = bytes && type == g.settings_property && format == 8 && !after ? xsettings_dark(bytes, count) : -1;
  if (bytes) XFree(bytes);
  theme_update();
}

static void settings_start(char* selection) {
  char* names[] = {selection, (char*)"_XSETTINGS_SETTINGS", (char*)"MANAGER"};
  Atom atoms[IW_COUNT(names)];
  XInternAtoms(g.dpy, names, (int)IW_COUNT(names), False, atoms);
  g.settings_selection = atoms[0];
  g.settings_property = atoms[1];
  g.settings_manager = atoms[2];
  XWindowAttributes root = {};
  if (XGetWindowAttributes(g.dpy, g.root, &root))
    XSelectInput(g.dpy, g.root, root.your_event_mask | StructureNotifyMask);
  settings_refresh();
}

// Takes the worker's result over once it is done: its values, and its connection for the loop
// (where an answer still pending arrives). False while the worker runs.
static bool theme_query_finish() {
  ThemeQuery* q = g.theme_query;
  if (!q) return true;
  pollfd p = {q->done_fd, POLLIN, 0};
  if (poll(&p, 1, 0) <= 0) return false;
  pthread_join(q->thread, nullptr);
  close(q->done_fd);
  g.theme_query = nullptr;
  g.theme_bus = q->bus;
  g.theme_buffered = q->bus && q->bus->get_dispatch_status(q->bus->conn) == 0;
  g.theme_serial = q->serial;
  g.portal = q->portal;
  swap(g.portal_owner.buf, q->owner.buf);
  heap_delete(q);
  theme_update();
  return true;
}

// The theme's descriptor is ready: the worker is done, or the bus sent something (the ReadAll
// answer, SettingChanged). A bus that went away is dropped (libdbus closes the socket when it
// notices, which a hung up or invalid descriptor tells too): no live changes from then on.
static void theme_ready(bool hangup) {
  if (g.theme_query) {
    theme_query_finish();
    return;
  }
  DBusApi* d = g.theme_bus;
  if (!d) return;
  g.theme_buffered = false;
  d->read_write(d->conn, 0);
  while (DBusMessage* m = d->pop_message(d->conn)) {
    portal_settings_message(d, m, &g.theme_serial, &g.portal, g.portal_owner);
    d->unref(m);
    theme_enqueue();  // retain each effective transition, but never call the app while draining the connection
  }
  if (hangup || !d->get_is_connected(d->conn)) {
    theme_bus_drop(d);
    g.theme_bus = nullptr;
    g.theme_serial = 0;
    g.portal = {};
    g.portal_owner.clear();
    theme_enqueue();
  }
  theme_publish();
}

// What the desktop's files say (read once).
static SystemTheme theme_from_files() {
  util::DesktopSettings s;
  ArenaScope scope(scratch());
  Str config = env_path(scratch(), "XDG_CONFIG_HOME");
  Str home = env_path(scratch(), "HOME");
  if (!config.len() && home.len()) config = home_join(scratch(), home, "/.config");
  if (config.len()) {
    auto read = [&](const char* name, void (*parse)(Str, util::DesktopSettings*)) {
      Array<u8> file;
      if (file_read(home_join(scratch(), config, name), &file)) parse(Str((const char*)file.data, file.len), &s);
    };
    const char* desktop = getenv("XDG_CURRENT_DESKTOP");
    if (desktop && strstr(desktop, "KDE")) read("/kdeglobals", util::kde_globals_ini);
    read("/gtk-4.0/settings.ini", util::gtk_settings_ini);
    read("/gtk-3.0/settings.ini", util::gtk_settings_ini);
  }
  return util::theme_from_desktop(s);
}

SystemTheme system_theme() {
  if (g.theme_read) return g.theme;
  g.process_dark = util::gtk_theme_dark(cstr(getenv("GTK_THEME")));
  g.theme_files = theme_from_files();
  if (g.dpy) {
    char name[48];
    snprintf(name, sizeof name, "_XSETTINGS_S%d", g.screen);
    settings_start(name);
  }
  if (ThemeQuery* q = g.theme_query) {
    u64 now = time_ns(), deadline = q->start + kPortalWaitNs;
    if (now < deadline) {
      pollfd p = {q->done_fd, POLLIN, 0};
      timespec left = {(time_t)((deadline - now) / 1000000000), (long)((deadline - now) % 1000000000)};
      ppoll(&p, 1, &left, nullptr);  // to the deadline, not the next whole millisecond
    }
    theme_query_finish();
  }
  g.theme = resolved_theme();
  g.theme_read = true;
  return g.theme;
}

// _GTK_THEME_VARIANT: mutter and the other window managers that draw GTK frames pick the dark or
// light variant for the window's decorations. The window's background shows before the first
// frame and in the new area of a growing window: the caption's color.
void window_set_chrome(Window* w, const WindowChrome& c) {
  if (w->dead || !w->xwin) return;
  bool first = !w->chrome_set;
  if (first || c.dark != w->chrome.dark) {
    Str v = c.dark ? Str("dark") : Str("light");
    XChangeProperty(g.dpy, w->xwin, g.gtk_theme_variant, g.utf8_string, 8, PropModeReplace, (const unsigned char*)v.ptr,
                    (int)v.len());
  }
  if (first || !(c.caption == w->chrome.caption))
    XSetWindowBackground(g.dpy, w->xwin, x11_pixel(c.caption.a ? c.caption : w->background));
  w->chrome = c;
  w->chrome_set = true;
  XFlush(g.dpy);
}

}  // namespace iw::platform
