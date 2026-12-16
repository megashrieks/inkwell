#pragma once
// OS-independent parts of the platform backends: data format conversions (UTF-16, CF_HTML,
// uri-list, DROPFILES, DIB to PNG), composition bookkeeping, XDND message packing, the Linux
// dialog helpers' command lines and the system theme's stored values. Pure functions over bytes,
// so tests/test_platform.cpp checks them on every OS. Every backend includes platform_util.cpp;
// results are allocated from the arena passed in.
#include "platform/platform.h"

namespace iw::platform::util {

#if IW_DEBUG
inline thread_local u8 loop_thread_token;
inline const u8* loop_thread_owner;
inline void record_loop_owner() { __atomic_store_n(&loop_thread_owner, &loop_thread_token, __ATOMIC_RELEASE); }
inline bool on_loop_thread_if_initialized() {
  const u8* owner = __atomic_load_n(&loop_thread_owner, __ATOMIC_ACQUIRE);
  return !owner || owner == &loop_thread_token;
}
#else
inline void record_loop_owner() {}
#endif

// An explicit frame (including a native repaint) wins over a simultaneous timed wake.
// A wake before a future explicit request does not consume that request.
struct FrameRequests {
  bool requested = false;
  u64 content_at = 0, wake_at = 0, runtime_at = 0;

  u64 next_at() const {
    u64 t = !content_at || (wake_at && wake_at < content_at) ? wake_at : content_at;
    return !t || (runtime_at && runtime_at < t) ? runtime_at : t;
  }
  bool due(u64 now) const {
    u64 t = next_at();
    return requested || (t && t <= now);
  }
  bool take_wake(u64 now) {
    bool timed = (wake_at && wake_at <= now) || (runtime_at && runtime_at <= now);
    bool wake = !requested && timed && (!content_at || content_at > now);
    if (!wake) content_at = 0;
    requested = false;
    if (wake_at <= now) wake_at = 0;  // a content frame must not consume a later external wake
    if (runtime_at <= now) runtime_at = 0;
    return wake;
  }
};

// PostedHolds alive (main thread); run_posted returns while there are any and sets deferred, and
// the last hold's end then wakes the loop (posted_wake, each backend's) so the tasks run.
inline u32 posted_holds = 0;
inline bool posted_deferred = false;
void posted_wake();

// Exclusive, replaceable UI-runtime deadline; borrowed only while the host owns this window.
u64* runtime_wake_slot(Window* w);

struct FrameCounts {
  u64 frames = 0, wakes = 0;

  void dispatch(Window* w, bool wake, App* const& owner, const bool& dead) {
    App* app = owner;
    if (wake) {
      wakes++;
      // The callback can pump a close. Window storage survives dispatch, but the app may not.
      if (app->handle_wake(w) || dead || owner != app) return;
    }
    frames++;
    app->on_frame(w);
  }
};

// ---------------------------------------------------------------------------------------------
// Text

// UTF-16 to UTF-8 (unpaired surrogates become U+FFFD), stopping at the first NUL.
using iw::utf16_to_utf8;
// UTF-8 to null-terminated UTF-16 (invalid UTF-8 becomes U+FFFD). *len: units without the NUL.
u16* utf8_to_utf16(Arena& a, Str s, usize* len = nullptr);
// Latin-1 (X11 STRING) to UTF-8.
Str latin1_to_utf8(Arena& a, Str s);
// s with invalid UTF-8 replaced by U+FFFD and NULs at the end removed (data from other apps).
// Returns s itself when it is valid.
Str sanitize_utf8(Arena& a, Str s);
// CRLF and lone CR become LF. Returns s itself when it has no CR.
Str normalize_newlines(Arena& a, Str s);
// LF becomes CRLF (Windows clipboard text); existing CRLF pairs stay.
Str lf_to_crlf(Arena& a, Str s);
// HTML bytes from another app as UTF-8: UTF-8 (BOM removed) or UTF-16 with a BOM or with the
// zero bytes of ASCII text giving the byte order away.
Str html_to_utf8(Arena& a, Slice<const u8> bytes);
// html without a leading <meta charset=...> tag (what the backends put in front when writing,
// and Chrome too): the charset is known once the bytes are UTF-8.
Str strip_meta_charset(Str html);
// True when url starts with a scheme ("https:", "mailto:", "x-app+1.0:"); drive letters ("C:")
// and paths are not URLs. open_url refuses the rest: a path could start a program.
bool has_url_scheme(Str url);
// Byte offset in the UTF-8 form of s[0, n) of the UTF-16 offset off (clamped to n).
u32 utf8_offset_of_utf16(const u16* s, usize n, usize off);
// UTF-16 offset of the byte offset off of UTF-8 text s (clamped to s.len()).
usize utf16_offset_of_utf8(Str s, usize off);

// ---------------------------------------------------------------------------------------------
// Windows clipboard formats (byte layouts only, no Windows headers)

// Wraps an HTML fragment in a CF_HTML ("HTML Format") envelope: the header's byte offsets
// (10 digits each) locate the document and the fragment within the UTF-8 data. No NUL appended.
Str cf_html_encode(Arena& a, Str fragment, Str source_url = {});
struct CfHtml {
  Str fragment;    // the copied HTML, between StartFragment and EndFragment
  Str html;        // the document the fragment sits in (StartHTML to EndHTML)
  Str source_url;  // SourceURL, when given
};
// Parses CF_HTML data (it may end with NULs). Offsets that do not match the fragment markers
// (writers that counted UTF-16 units, or garbage) lose to the <!--StartFragment--> and
// <!--EndFragment--> comments. Returns false when data has no CF_HTML header.
bool cf_html_decode(Str data, CfHtml* out);

// Paths of a DROPFILES block (CF_HDROP), UTF-16 or ANSI (bytes taken as Latin-1).
Slice<const Str> hdrop_paths(Arena& a, Slice<const u8> data);
// A DROPFILES block of paths (UTF-16, double NUL terminated).
Slice<const u8> hdrop_encode(Arena& a, Slice<const Str> paths);
// What a "Preferred DropEffect" DWORD asks of its files (Explorer copies say DROPEFFECT_COPY |
// DROPEFFECT_LINK, cuts DROPEFFECT_MOVE): copy unless it allows no copy, then move, then link.
// Data shorter than a DWORD reads as a copy.
DropEffect preferred_effect_parse(Slice<const u8> data);
// The DROPEFFECT bits Explorer writes for an effect (a copy also allows a link, as Explorer's do).
u32 preferred_effect_encode(DropEffect e);

// ---------------------------------------------------------------------------------------------
// Images

// An RGBA8 image (straight alpha, rows of stride bytes) as a PNG file. The deflate blocks are
// stored, not compressed: fast and exact, for handing clipboard images to the PNG decoder.
Slice<const u8> png_encode_rgba(Arena& a, const u8* rgba, u32 w, u32 h, usize stride);
// A Windows DIB (CF_DIB, CF_DIBV5: an info header, masks, palette, pixels) as a PNG file.
// 1, 4, 8, 16, 24 and 32 bits per pixel, bottom-up or top-down; a 32-bit image whose alpha is all
// zero is opaque. Empty for compressed (RLE, JPEG) or malformed data; BI_PNG returns the PNG.
Slice<const u8> dib_to_png(Arena& a, Slice<const u8> dib);
// A BMP file (a DIB after the 14-byte file header) as a PNG file.
Slice<const u8> bmp_to_png(Arena& a, Slice<const u8> bmp);
u32 crc32(const u8* p, usize n, u32 crc = 0);
u32 adler32(const u8* p, usize n, u32 adler = 1);

// ---------------------------------------------------------------------------------------------
// URIs (X11 text/uri-list, file dialogs)

// %XX escapes decoded (invalid escapes stay as written).
Str percent_decode(Arena& a, Str s);
// file:// URI of an absolute path, bytes outside the unreserved set and '/' escaped. Windows
// paths ("C:\a b") become file:///C:/a%20b.
Str file_uri(Arena& a, Str path);
// The path of a file:// URI (file:///p, file://localhost/p; other hosts are not local), decoded;
// empty for other URIs. file:///C:/x gives C:/x.
Str file_uri_path(Arena& a, Str uri);
// The local paths of a text/uri-list (comments and other schemes skipped).
Slice<const Str> uri_list_paths(Arena& a, Str list);
// A text/uri-list of paths (CRLF after every URI).
Str uri_list_encode(Arena& a, Slice<const Str> paths);
// x-special/gnome-copied-files, the GNOME file managers' clipboard files: "copy" or "cut", then
// one URI per line (no line break at the end). Links are copies here.
Str gnome_copied_files_encode(Arena& a, Slice<const Str> paths, DropEffect e);
// Its local paths, and *effect: DropMove for "cut", DropCopy otherwise (a missing or unknown
// first line too). CRLF and NULs at the end are taken.
Slice<const Str> gnome_copied_files_parse(Arena& a, Str data, DropEffect* effect);
// application/x-kde-cutselection, Dolphin's mark of a cut next to its text/uri-list: "1".
bool kde_cut_selection(Slice<const u8> data);

// ---------------------------------------------------------------------------------------------
// Composition

// A preedit as composition events carry it.
struct ImeText {
  Str text;
  u32 caret = 0;  // byte offset
  Slice<const ImeSegment> segments;
};
// The preedit of code points cps[0, n) with a style per code point (null: all Input) and the
// caret before code point caret. Adjacent code points with the same style share a segment.
ImeText ime_text(Arena& a, const u32* cps, const ImeStyle* styles, usize n, usize caret);
// The same for UTF-16 text with a style per UTF-16 unit and the caret as a UTF-16 offset.
ImeText ime_text_utf16(Arena& a, const u16* s, const ImeStyle* styles, usize n, usize caret);
// Committed text as CompositionEnd carries it: s without the control characters (code points
// below 32, and 127) that the Text events after it skip, so both carry the same code points.
// s itself when it has none; otherwise a copy in the arena.
// ime_committed(a, "a\tb") == "ab"; ime_committed(a, "\xE6\x97\xA5").ptr is the argument's.
Str ime_committed(Arena& a, Str s);
// Windows IMM attribute values (ATTR_INPUT...) and X11 XIMFeedback bits as styles.
ImeStyle ime_style_of_imm_attr(u8 attr);
ImeStyle ime_style_of_xim_feedback(unsigned long feedback);

// The preedit buffer an X input method edits through its draw and caret callbacks (positions in
// characters).
struct XimPreedit {
  Array<u32> chars;
  Array<unsigned long> feedback;  // XIMFeedback per character
  u32 caret = 0;
  // PreeditDraw: replaces chg_length characters at chg_first with n new ones (cps null and fb
  // non-null: only the feedback of n characters at chg_first changes).
  void draw(i32 caret, i32 chg_first, i32 chg_length, const u32* cps, const unsigned long* fb, u32 n);
  // PreeditCaret: moves the caret (XIMCaretDirection values) and returns the new position.
  i32 move_caret(i32 position, i32 direction);
  void clear();
  ImeText text(Arena& a) const;
};

// ---------------------------------------------------------------------------------------------
// XDND (X11 drag and drop, version 5): the ClientMessage data.l arrays. Atoms and windows are
// unsigned long, as in Xlib.

struct XdndEnter {
  unsigned long source = 0;
  u32 version = 0;
  bool more_types = false;  // the types are in the source's XdndTypeList property
  unsigned long types[3] = {};
};
XdndEnter xdnd_parse_enter(const long* l);
struct XdndPosition {
  unsigned long source = 0;
  i32 x = 0, y = 0;  // root window coordinates
  unsigned long time = 0;
  unsigned long action = 0;
};
XdndPosition xdnd_parse_position(const long* l);
// The target's XdndStatus answer. accept: drops here are welcome with action.
void xdnd_status(long* l, unsigned long target, bool accept, unsigned long action);
// The target's XdndFinished after a drop.
void xdnd_finished(long* l, unsigned long target, bool accepted, unsigned long action);

// The source's side. Enter: the first three types (more_types when there are more: the rest go in
// the XdndTypeList property); position: root coordinates and the action the source suggests.
void xdnd_pack_enter(long* l, unsigned long source, u32 version, const unsigned long* types, u32 count);
void xdnd_pack_position(long* l, unsigned long source, i32 x, i32 y, unsigned long time, unsigned long action);
void xdnd_pack_leave(long* l, unsigned long source);
void xdnd_pack_drop(long* l, unsigned long source, unsigned long time);
struct XdndReply {
  unsigned long target = 0;
  bool accept = false;
  unsigned long action = 0;  // none when not accepted
};
// The target's XdndStatus.
XdndReply xdnd_parse_status(const long* l);
// The target's XdndFinished. Before version 5 it says nothing but that the drop is over: accept
// and action then come from the last status.
XdndReply xdnd_parse_finished(const long* l, u32 version, XdndReply last_status);
// The effect a drag source suggests from the modifier keys, as GTK and Qt: Shift moves, Ctrl
// copies, both link; none copies. One allowed instead when not (copy, else move, else link).
DropEffect xdnd_source_effect(u8 mods, u8 allowed);

// ---------------------------------------------------------------------------------------------
// File dialogs on Linux

// Glob patterns of a filter ("*.md;*.markdown" or "*.md *.markdown"), trimmed.
Slice<const Str> filter_patterns(Arena& a, Str patterns);
// zenity and kdialog command lines (argv, null-terminated) for a dialog. parent_xid: the X window
// to attach to (0: none).
const char* const* zenity_argv(Arena& a, const FileDialogDesc& d);
const char* const* kdialog_argv(Arena& a, const FileDialogDesc& d, unsigned long parent_xid);
// The paths a dialog helper printed, one per line.
Slice<const Str> dialog_output_paths(Arena& a, Str out);
// A user-dirs.dirs entry (key "XDG_DOCUMENTS_DIR") with $HOME expanded; empty when absent.
Str xdg_user_dir(Arena& a, Str file, Str key, Str home);

// ---------------------------------------------------------------------------------------------
// System theme: what the OSes store, as SystemTheme fields

// Windows: the DWM AccentColor registry value (0xAABBGGRR) and DwmGetColorizationColor's
// (0xAARRGGBB), opaque.
Color color_from_abgr(u32 v);
Color color_from_argb(u32 v);

// What a Linux desktop's settings files say; -1 (alpha 0 for the accent): nothing.
struct DesktopSettings {
  i32 dark = -1;
  i32 reduced_motion = -1;
  Color accent;
};
// A GTK theme name: 1 for a dark one ("Adwaita-dark", GTK_THEME's "Adwaita:dark"), 0 for another,
// -1 for none.
i32 gtk_theme_dark(Str name);
// GTK's settings.ini ([Settings] gtk-application-prefer-dark-theme, else a dark gtk-theme-name;
// gtk-enable-animations) and KDE's kdeglobals (the window background of the color scheme, else
// its name; AccentColor; [KDE] AnimationDurationFactor 0): each fills only what s does not know
// yet, so the first file read wins.
void gtk_settings_ini(Str ini, DesktopSettings* s);
void kde_globals_ini(Str ini, DesktopSettings* s);
SystemTheme theme_from_desktop(const DesktopSettings& s);

// The xdg-desktop-portal's Settings values: org.freedesktop.appearance color-scheme (0 no
// preference, 1 prefer dark, 2 prefer light), contrast (0 no preference, 1 higher), reduced-motion
// (0 no preference, 1 reduced) and accent-color (sRGB components in [0, 1]; any outside means
// unset), and GNOME's org.gnome.desktop.interface enable-animations. -1: the portal did not say.
struct PortalAppearance {
  i64 color_scheme = -1;
  i64 contrast = -1;
  i64 reduced_motion = -1;
  i64 animations = -1;
  f64 accent[3] = {-1, -1, -1};
};
// The theme the portal's values give over base (what the files said): no preference keeps base's
// dark (the desktop's default theme), an unset accent keeps base's; motion is reduced when either
// portal setting says so.
SystemTheme theme_from_portal(const PortalAppearance& p, const SystemTheme& base);

// ---------------------------------------------------------------------------------------------
// Data

// A deep copy of d (strings, paths and custom data) allocated from a.
TransferData transfer_copy(Arena& a, const TransferData& d);
// A null-terminated copy of s.
char* cstr_dup(Arena& a, Str s);
// s with a ".ext" or "*.ext" pattern's extension, without the dot ("md"); empty for "*" or "*.*".
Str pattern_extension(Str pattern);

// ---------------------------------------------------------------------------------------------
// Tests (implemented by each backend)

// Routes the clipboard to a private one, so tests do not clobber the user's or each other's
// (several test processes may run at once): X11 selections named after the app's helper window
// stand for CLIPBOARD, PRIMARY and XdndSelection (and the clipboard manager), macOS a uniquely
// named pasteboard. Windows has one clipboard per session: turning it on takes a lock other test
// processes wait for (Local\inkwell-test-clipboard) and saves the clipboard's contents; turning it
// off restores them and lets the lock go, and every write meanwhile stays out of clipboard
// history. False when that failed (Windows: the lock or the clipboard stayed busy): turning it on
// then left the clipboard untouched; turning it off could not put the contents back yet, so they
// and the lock are kept, and go back when it is turned on again, or as the process exits.
bool test_private_clipboard(bool on);
// False when no app can use the clipboard now, so clipboard tests can only skip: Windows while the
// session is locked (the lock screen keeps every app off the clipboard). True elsewhere.
bool test_clipboard_usable();

}  // namespace iw::platform::util
