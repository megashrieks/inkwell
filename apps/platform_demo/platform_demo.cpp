// Platform demo: a window that logs what the platform layer reports, for checking the clipboard,
// input methods, drag and drop, file dialogs and the system theme by hand on each OS. Log lines
// also go to stdout.
//
//   Typing goes to the input line at the bottom. A composition (Japanese, Chinese, Korean input
//   methods; dead keys on X11) shows underlined at the caret: thin lines for typed or converted
//   clauses, a thick line for the target clause. Its candidate list should open right below the
//   caret. Enter logs the line, Backspace deletes. Ctrl+:
//     C  copy text and HTML (and a custom format)    Shift+C  copy a PNG image with text
//     V  paste: log every format                      Shift+V  log the formats on offer
//     P  set the primary selection (X11)              middle click: paste the primary selection
//     O  open dialog (several files)  S  save dialog  D  folder dialog
//     U  open https://example.com     R  reveal the last chosen path (else this executable)
//     K  log known folders            I  input methods off/on   E  commit the composition
//   Drop files, text, HTML or images anywhere: plain drops copy, Shift moves, Ctrl+Shift links.
//   The system theme (apps and shell dark or light, high contrast, reduced motion, accent) is
//   logged at startup and on every change (switch the app mode in the OS settings).
//   Esc quits.
//
// Input methods to try (none ship enabled on a fresh U.S. setup):
//   Windows: Settings > Time & language > Language & region > Add a language > Japanese (or in
//     PowerShell: $l = Get-WinUserLanguageList; $l.Add('ja-JP'); Set-WinUserLanguageList $l -Force).
//     Win+Space selects it, Alt+` switches to kana. Type "nihongo": the preedit shows underlined;
//     Space converts (again: the candidate list, at the caret); Enter commits.
//   macOS: System Settings > Keyboard > Input Sources > + > Japanese (Romaji), Ctrl+Space
//     selects it. On the U.S. layout Option+E then E is a dead key: a composition, then "é".
//   Linux: an XIM server, for example ibus with Anthy (apt install ibus ibus-anthy; ibus-daemon
//     -drx; ibus engine anthy) and XMODIFIERS=@im=ibus in this app's environment. Without
//     XMODIFIERS, Xlib's own input method handles dead keys and the Compose key.
//
// Non-interactive checks, for scripts that compare with another clipboard implementation:
//   --paste            log the clipboard's formats and contents, then exit
//   --paste-primary    the same for the primary selection (X11)
//   --copy             copy the sample text, HTML and custom data; --copy-image: the sample image
//   --serve MS         after --copy: keep running MS milliseconds (X11 serves its selection)
//   --dialog KIND      show an open, save or folder dialog, log the result, exit
//   --folders          log the known folders, exit
//
// Unity build: the implementation files are included at the end.
#include "base/base.h"
#include "gpu/gpu.h"
#include "platform/platform.h"
#include "text/glyph_atlas.h"

#include <stdio.h>
#include <stdlib.h>

namespace demo {
using namespace iw;
namespace pf = iw::platform;

constexpr Color kBackground = rgb(0x14161B);
constexpr Color kText = rgb(0xE6E8EB);
constexpr Color kDim = rgb(0x8B93A1);
constexpr Color kAccent = rgb(0x7AA2F7);
constexpr Color kWarn = rgb(0xF2B544);
constexpr f32 kPx = 14;
constexpr i32 kAtlasSize = 1024;
constexpr u32 kMaxLines = 400;
constexpr Str kCustomType = "application/x-inkwell-demo";

#if IW_OS_WINDOWS
constexpr Str kFont = "C:/Windows/Fonts/segoeui.ttf";
constexpr Str kFallbacks[] = {"C:/Windows/Fonts/msgothic.ttc", "C:/Windows/Fonts/malgun.ttf"};
#elif IW_OS_MACOS
constexpr Str kFont = "/System/Library/Fonts/Supplemental/Arial.ttf";
constexpr Str kFallbacks[] = {"/System/Library/Fonts/Supplemental/Arial Unicode.ttf"};
#else
constexpr Str kFont = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";
constexpr Str kFallbacks[] = {"/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
                              "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
                              "/usr/share/fonts/truetype/arphic/uming.ttc"};
#endif

const char* format_names(u8 f, char* buf, usize cap) {
  snprintf(buf, cap, "%s%s%s%s", f & pf::FormatText ? "text " : "", f & pf::FormatHtml ? "html " : "",
           f & pf::FormatPng ? "png " : "", f & pf::FormatFiles ? "files " : "");
  if (!f) snprintf(buf, cap, "none");
  return buf;
}

const char* effect_name(u8 e) {
  return e == pf::DropCopy ? "copy" : e == pf::DropMove ? "move" : e == pf::DropLink ? "link" : e ? "several" : "none";
}

// A w x h gradient as a PNG file, for copying an image.
Slice<const u8> make_png(Arena& a, u32 w, u32 h);
void sleep_ms(u32 ms);

struct Demo final : pf::App {
  pf::Window* win = nullptr;
  gpu::Backend* backend = nullptr;
  gpu::DrawList dl;
  text::Font font;
  text::Font fallbacks[IW_COUNT(kFallbacks)];
  bool fallback_ok[IW_COUNT(kFallbacks)] = {};
  text::GlyphAtlas atlas;
  gpu::Texture atlas_tex = 0;
  bool atlas_full = false;
  V2i size;
  f32 scale = 1;
  const char* argv0 = "";

  Array<String> lines;
  String input;    // committed text of the input line
  String preedit;  // the composition, empty when none
  u32 preedit_caret = 0;
  Array<pf::ImeSegment> segments;
  bool ime_on = true;
  bool dragging = false;
  u8 last_effect = 0xFF;
  String last_path;
  Rect ime_rect;
  bool quit_after_dialog = false;

  void log(const char* fmt, ...) IW_PRINTF(2, 3) {
    String s;
    va_list ap;
    va_start(ap, fmt);
    s.vappendf(fmt, ap);
    va_end(ap);
    printf("%s\n", s.c_str());
    fflush(stdout);
    Str all = s.str();
    usize start = 0;
    for (usize i = 0; i <= all.len(); i++) {
      if (i < all.len() && all[i] != '\n') continue;
      if (lines.len >= kMaxLines) lines.remove(0);
      lines.push(String(sub(all, start, i - start)));
      start = i + 1;
    }
    if (win) pf::window_request_frame(win);
  }

  // A one-line excerpt of s for the log.
  static String excerpt(Str s, usize max_bytes = 160) {
    String o;
    usize n = 0;
    for (usize i = 0; i < s.len() && n < max_bytes;) {
      u32 cp;
      u32 k = utf8_decode(s.ptr + i, s.len() - i, &cp);
      if (cp == '\n') o.append("\\n");
      else if (cp == '\r') o.append("\\r");
      else if (cp == '\t') o.append("\\t");
      else o.append(Str(s.ptr + i, k));
      i += k;
      n += k;
    }
    if (s.len() > max_bytes) o.appendf("... (%zu bytes)", s.len());
    return o;
  }

  void log_data(const char* what, const pf::TransferData& d) {
    char buf[64];
    log("%s: formats %s", what, format_names(d.formats(), buf, sizeof buf));
    if (d.text.len()) log("  text: \"%s\"", excerpt(d.text).c_str());
    if (d.html.len()) log("  html: %s", excerpt(d.html).c_str());
    if (d.png.len) {
      u32 w = 0, h = 0;
      if (d.png.len >= 24 && memcmp(d.png.data + 1, "PNG", 3) == 0) {
        w = ((u32)d.png[16] << 24) | ((u32)d.png[17] << 16) | ((u32)d.png[18] << 8) | d.png[19];
        h = ((u32)d.png[20] << 24) | ((u32)d.png[21] << 16) | ((u32)d.png[22] << 8) | d.png[23];
      }
      log("  png: %zu bytes, %u x %u", d.png.len, w, h);
    }
    for (Str f : d.files) log("  file: %.*s", (int)f.len(), f.ptr);
    for (const pf::CustomData& c : d.custom)
      log("  %.*s: %zu bytes \"%s\"", (int)c.type.len(), c.type.ptr, c.bytes.len,
          excerpt(Str((const char*)c.bytes.data, c.bytes.len), 60).c_str());
  }

  // -------------------------------------------------------------------------------------------
  // Commands

  void copy(bool image) {
    ArenaScope scope(scratch());
    const char* custom = "{\"demo\": \"custom data\"}";
    pf::CustomData cd[] = {{kCustomType, {(const u8*)custom, strlen(custom)}}};
    pf::TransferData d = {.text = "inkwell platform demo: caf\xC3\xA9 \xE6\x97\xA5\xE6\x9C\xAC \xF0\x9F\x98\x80\nsecond line",
                          .html = "<p><b>inkwell</b> platform demo: <i>caf\xC3\xA9</i> \xE6\x97\xA5\xE6\x9C\xAC "
                                  "\xF0\x9F\x98\x80</p><ul><li>second line</li></ul>",
                          .custom = {cd, 1}};
    if (image) d = {.text = "an inkwell demo image (64 x 48 gradient)", .png = make_png(scratch(), 64, 48)};
    bool ok = pf::clipboard_write(d);
    char buf[64];
    log("copy (%s): %s", format_names(d.formats(), buf, sizeof buf), ok ? "ok" : "FAILED");
  }

  void paste(pf::Selection sel) {
    u64 t0 = time_ns();
    ArenaScope scope(scratch());
    pf::TransferData d;
    Str types[] = {kCustomType};
    bool ok = pf::clipboard_read(scratch(), &d, pf::FormatAll, {types, 1}, sel);
    f64 ms = ms_since(t0);
    const char* what = sel == pf::Selection::Primary ? "paste primary" : "paste";
    if (!ok) {
      log("%s: nothing (%.1f ms)", what, ms);
      return;
    }
    char title[64];
    snprintf(title, sizeof title, "%s (%.1f ms)", what, ms);
    log_data(title, d);
  }

  void dialog(pf::FileDialogKind kind) {
    static const pf::FileFilter filters[] = {{"Markdown", "*.md;*.markdown"}, {"Text", "*.txt"}, {"All files", "*"}};
    pf::FileDialogDesc d = {.kind = kind, .parent = win, .filters = {filters, IW_COUNT(filters)}};
    if (kind == pf::FileDialogKind::Open) {
      d.title = "Open notes (platform demo)";
      d.multiple = true;
    } else if (kind == pf::FileDialogKind::Save) {
      d.title = "Save notes (platform demo)";
      d.name = "notes.md";
    }
    log("dialog: opening (the window keeps running meanwhile)");
    pf::file_dialog(d, [app = this](const pf::FileDialogResult& r) { app->dialog_done(r); });
  }

  void dialog_done(const pf::FileDialogResult& r) {
    if (r.error.len()) {
      log("dialog: error: %.*s", (int)r.error.len(), r.error.ptr);
    } else if (!r.paths.len) {
      log("dialog: cancelled");
    } else {
      log("dialog: %zu path(s), filter %d", r.paths.len, r.filter);
      for (Str p : r.paths) log("  %.*s", (int)p.len(), p.ptr);
      last_path = String(r.paths[0]);
    }
    if (quit_after_dialog) pf::quit(0);
  }

  void known_folders() {
    static const char* names[] = {"home", "documents", "desktop", "downloads", "config", "data", "cache", "temp"};
    ArenaScope scope(scratch());
    for (u32 i = 0; i < IW_COUNT(names); i++) {
      Str p = pf::known_folder(scratch(), (pf::Folder)i);
      log("folder %s: %.*s", names[i], (int)p.len(), p.ptr);
    }
  }

  void reveal() {
    String path = last_path.len() ? String(last_path.str()) : String(cstr(argv0));
    log("reveal %s: %s", path.c_str(), pf::reveal_path(path.str()) ? "started" : "FAILED");
  }

  void log_theme(const char* what) {
    pf::SystemTheme t = pf::system_theme();
    log("%s: %s apps, %s shell, high contrast %s, reduced motion %s, accent %s#%02x%02x%02x", what, t.dark ? "dark" : "light",
        t.shell_dark ? "dark" : "light", t.high_contrast ? "on" : "off", t.reduced_motion ? "on" : "off",
        t.accent.a ? "" : "(none) ", t.accent.r, t.accent.g, t.accent.b);
  }

  // -------------------------------------------------------------------------------------------
  // Events

  void on_event(pf::Window*, const pf::Event& e) override {
    using K = pf::EventKind;
    switch (e.kind) {
      case K::Close: close(); break;
      case K::Resize:
      case K::Scale: resized(); break;
      case K::Expose: pf::window_request_frame(win); break;
      case K::KeyDown: key(e); break;
      case K::Text:
        input.append(e.text);
        pf::window_request_frame(win);
        break;
      case K::CompositionStart: log("composition start"); break;
      case K::CompositionUpdate: {
        preedit.clear();
        preedit.append(e.text);
        preedit_caret = e.caret;
        segments.clear();
        String segs;
        for (const pf::ImeSegment& s : e.segments) {
          segments.push(s);
          segs.appendf(" [%u,%u)%s", s.start, s.end,
                       s.style == pf::ImeStyle::Target ? "target" : s.style == pf::ImeStyle::Converted ? "converted" : "input");
        }
        log("composition update: \"%s\" caret %u%s", excerpt(e.text).c_str(), e.caret, segs.c_str());
        break;
      }
      case K::CompositionEnd:
        preedit.clear();
        segments.clear();
        log("composition end");
        break;
      case K::MouseDown:
        if (e.button == pf::MouseButton::Middle) paste(pf::Selection::Primary);
        break;
      case K::DragEnter:
      case K::DragOver: {
        bool shift = e.mods & pf::ModShift, ctrl = e.mods & pf::ModCtrl;
        pf::DropEffect want = shift && ctrl ? pf::DropLink : shift ? pf::DropMove : pf::DropCopy;
        pf::window_set_drop_effect(win, want);
        if (e.kind == K::DragEnter || want != last_effect) {
          char buf[64];
          log("%s at (%.0f, %.0f): offers %s, source allows %s%s%s, answer %s", e.kind == K::DragEnter ? "drag enter" : "drag over",
              (f64)e.pos.x, (f64)e.pos.y, format_names(e.formats, buf, sizeof buf), e.effects & pf::DropCopy ? "copy " : "",
              e.effects & pf::DropMove ? "move " : "", e.effects & pf::DropLink ? "link " : "", effect_name(want));
          last_effect = want;
        }
        if (!dragging) {
          dragging = true;
          pf::window_request_frame(win);
        }
        break;
      }
      case K::DragLeave:
        log("drag leave");
        dragging = false;
        last_effect = 0xFF;
        pf::window_request_frame(win);
        break;
      case K::SystemTheme: log_theme("system theme changed"); break;
      case K::Drop: {
        char title[96];
        snprintf(title, sizeof title, "drop at (%.0f, %.0f), %s", (f64)e.pos.x, (f64)e.pos.y, effect_name(last_effect));
        if (e.data) log_data(title, *e.data);
        if (e.data && e.data->files.len) last_path = String(e.data->files[0]);
        dragging = false;
        last_effect = 0xFF;
        break;
      }
      default: break;
    }
  }

  void key(const pf::Event& e) {
    using pf::Key;
    bool ctrl = (e.mods & pf::ModCtrl) || (e.mods & pf::ModSuper), shift = e.mods & pf::ModShift;
    if (e.key == Key::Escape) {
      close();
      return;
    }
    if (e.key == Key::Enter || e.key == Key::KpEnter) {
      log("input: \"%s\"", input.c_str());
      input.clear();
      return;
    }
    if (e.key == Key::Backspace) {
      Str s = input.str();
      usize n = s.len();
      while (n && ((u8)s[n - 1] & 0xC0) == 0x80) n--;  // back to the code point's first byte
      if (n) n--;
      String rest(sub(s, 0, n));
      input = move(rest);
      pf::window_request_frame(win);
      return;
    }
    if (!ctrl) return;
    switch (e.key) {
      case Key::C: copy(shift); break;
      case Key::V:
        if (shift) {
          char buf[64];
          log("on the clipboard: %s, %s: %s", format_names(pf::clipboard_formats(), buf, sizeof buf), kCustomType.ptr,
              pf::clipboard_has(kCustomType) ? "yes" : "no");
        } else {
          paste(pf::Selection::Clipboard);
        }
        break;
      case Key::P: {
        bool ok = pf::clipboard_write({.text = "inkwell demo primary selection"}, pf::Selection::Primary);
        log("primary selection set: %s", ok ? "ok" : "not on this OS");
        break;
      }
      case Key::O: dialog(pf::FileDialogKind::Open); break;
      case Key::S: dialog(pf::FileDialogKind::Save); break;
      case Key::D: dialog(pf::FileDialogKind::Folder); break;
      case Key::U: log("open url: %s", pf::open_url("https://example.com") ? "started" : "FAILED"); break;
      case Key::R: reveal(); break;
      case Key::K: known_folders(); break;
      case Key::I:
        ime_on = !ime_on;
        pf::window_set_ime_enabled(win, ime_on);
        log("input methods %s", ime_on ? "on" : "off");
        break;
      case Key::E: pf::window_ime_finish(win, true); break;
      default: break;
    }
  }

  void close() {
    if (!win) return;
    heap_delete(backend);
    backend = nullptr;
    pf::window_destroy(win);
    win = nullptr;
  }

  void resized() {
    size = pf::window_size_px(win);
    scale = pf::window_scale(win);
    backend->resize(size);
    pf::window_request_frame(win);
  }

  // -------------------------------------------------------------------------------------------
  // Drawing

  const text::Font* font_for(u32 cp, u16* glyph) {
    *glyph = text::font_glyph(font, cp);
    if (*glyph || cp < 0x80) return &font;
    for (u32 i = 0; i < IW_COUNT(kFallbacks); i++) {
      if (!fallback_ok[i]) continue;
      if (u16 g = text::font_glyph(fallbacks[i], cp)) {
        *glyph = g;
        return &fallbacks[i];
      }
    }
    return &font;
  }

  f32 advance(Str s, f32 px) {
    f32 x = 0;
    for (usize i = 0; i < s.len();) {
      u32 cp;
      i += utf8_decode(s.ptr + i, s.len() - i, &cp);
      u16 g;
      const text::Font* f = font_for(cp, &g);
      x += (f32)text::font_advance(*f, g) * text::font_scale(*f, px);
    }
    return x;
  }

  f32 draw_text(f32 x, f32 y, Str s, Color c, f32 px) {
    f32 by = roundf(y);
    for (usize i = 0; i < s.len();) {
      u32 cp;
      i += utf8_decode(s.ptr + i, s.len() - i, &cp);
      u16 g;
      const text::Font* f = font_for(cp, &g);
      u32 subpx;
      i32 ix = text::pen_snap(x, &subpx);
      text::GlyphBitmap b;
      if (!text::atlas_glyph(&atlas, *f, g, px, subpx, &b)) atlas_full = true;
      else if (b.w)
        dl.glyph(rect_xywh((f32)(ix + b.ox), by + (f32)b.oy, (f32)b.w, (f32)b.h), {b.x, b.y, b.x + b.w, b.y + b.h}, c, atlas_tex);
      x += (f32)text::font_advance(*f, g) * text::font_scale(*f, px);
    }
    return x;
  }

  void build() {
    atlas_full = false;
    dl.reset();
    dl.clear = kBackground;
    dl.damage.push({0, 0, size.x, size.y});
    f32 px = kPx * scale, lh = roundf(px * 1.45f), m = roundf(12 * scale);
    f32 asc = (f32)font.ascender * text::font_scale(font, px);
    // The input line, with the composition at its end.
    f32 input_top = (f32)size.y - m - lh * 1.6f;
    dl.rounded({m, input_top, (f32)size.x - m, (f32)size.y - m}, rgb(0x1E2128), 6 * scale);
    f32 base = roundf(input_top + (lh * 1.6f - lh) / 2 + asc);
    f32 x = draw_text(m + 10 * scale, base, input.str(), kText, px);
    f32 caret_x = x;
    if (preedit.len()) {
      Str p = preedit.str();
      for (const pf::ImeSegment& s : segments) {
        f32 x0 = x + advance(sub(p, 0, s.start), px), x1 = x + advance(sub(p, 0, s.end), px);
        bool target = s.style == pf::ImeStyle::Target;
        dl.rect({x0 + scale, base + 3 * scale, x1 - scale, base + 3 * scale + (target ? 2 : 1) * scale}, target ? kAccent : kDim);
      }
      if (!segments.len) dl.rect({x, base + 3 * scale, x + advance(p, px), base + 4 * scale}, kDim);
      caret_x = x + advance(sub(p, 0, preedit_caret), px);
      draw_text(x, base, p, kAccent, px);
    }
    dl.rect({roundf(caret_x), base - asc, roundf(caret_x) + scale, base - asc + lh}, kText);
    // The input method's candidate list goes below the caret.
    Rect ime = {caret_x / scale, (base - asc) / scale, caret_x / scale + 1, (base - asc + lh) / scale};
    if (!(ime == ime_rect)) {
      ime_rect = ime;
      pf::window_set_ime_rect(win, ime);
    }
    // Log lines, newest at the bottom.
    f32 y = input_top - m;
    for (u32 i = lines.len; i-- > 0 && y > m + lh;) {
      Str s = lines[i].str();
      Color c = starts_with(s, "  ") ? kDim : find(s, Str("FAILED")) >= 0 ? kWarn : kText;
      draw_text(m, y - lh + asc, s, c, px);
      y -= lh;
    }
    dl.rect({0, 0, (f32)size.x, m + lh}, rgb(0x0F1115));
    draw_text(m, roundf(m / 2 + asc), "Ctrl+ C copy  Shift+C copy image  V paste  Shift+V formats  P primary  O open  S save  "
                                      "D folder  U url  R reveal  K folders  I ime  E commit  |  drop anything here  |  Esc quit",
              kDim, px * 0.9f);
    if (dragging) {
      f32 t = 3 * scale;
      gpu::Quad& q = dl.rounded({t, t, (f32)size.x - t, (f32)size.y - t}, rgba(0x00000000), 8 * scale);
      q.border = gpu::fx(t);
      q.border_color = kAccent;
    }
  }

  void on_frame(pf::Window*) override {
    if (!backend || size.x <= 0 || size.y <= 0) return;
    build();
    if (atlas_full) {
      text::atlas_clear(&atlas);
      build();
    }
    if (!atlas.dirty.empty()) {
      backend->texture_update(atlas_tex, atlas.dirty, atlas.pixels + (usize)atlas.dirty.y0 * (usize)atlas.size + (usize)atlas.dirty.x0,
                              atlas.size);
      atlas.dirty = {};
    }
    backend->render(dl);
  }
};

}  // namespace demo

int main(int argc, char** argv) {
  using namespace iw;
  using namespace demo;
  Demo app;
  app.argv0 = argc > 0 ? argv[0] : "";
  const char* dialog = nullptr;
  bool paste = false, paste_primary = false, copy = false, copy_image = false, folders = false;
  i64 serve_ms = 0;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--paste") == 0) paste = true;
    else if (strcmp(argv[i], "--paste-primary") == 0) paste_primary = true;
    else if (strcmp(argv[i], "--copy") == 0) copy = true;
    else if (strcmp(argv[i], "--copy-image") == 0) copy_image = true;
    else if (strcmp(argv[i], "--folders") == 0) folders = true;
    else if (strcmp(argv[i], "--serve") == 0 && i + 1 < argc) serve_ms = strtoll(argv[++i], nullptr, 10);
    else if (strcmp(argv[i], "--dialog") == 0 && i + 1 < argc) dialog = argv[++i];
  }
  if (!pf::init()) IW_PANIC("platform init failed");
  if (paste || paste_primary || copy || copy_image || folders) {
    if (copy || copy_image) app.copy(copy_image);
    if (paste) app.paste(pf::Selection::Clipboard);
    if (paste_primary) app.paste(pf::Selection::Primary);
    if (folders) app.known_folders();
    for (u64 end = time_ns() + (u64)max<i64>(serve_ms, 0) * 1000000ull; time_ns() < end;) {
      pf::pump();
      sleep_ms(5);
    }
    pf::shutdown();
    return 0;
  }
  String err;
  if (!text::font_load(&app.font, kFont, 0, &err)) IW_PANIC("font: %s", err.c_str());
  for (u32 i = 0; i < IW_COUNT(kFallbacks); i++) app.fallback_ok[i] = text::font_load(&app.fallbacks[i], kFallbacks[i], 0);
  app.win = pf::window_create({.title = "inkwell platform demo", .width = 1000, .height = 640, .background = kBackground}, &app);
  if (!app.win) IW_PANIC("cannot create the window");
  pf::window_set_chrome(app.win, {.dark = true, .caption = kBackground, .text = kText});
  text::atlas_init(&app.atlas, kAtlasSize);
  app.backend = gpu::create_cpu_backend(pf::window_native(app.win));
  app.atlas_tex = app.backend->texture_create(kAtlasSize, kAtlasSize, gpu::TexFormat::R8);
  Str custom[] = {kCustomType};
  pf::window_set_drop_target(app.win, true, {custom, 1});
  app.resized();
  app.log("inkwell platform demo: type (input methods welcome), Ctrl+C / Ctrl+V, drop things here, Ctrl+O / S / D dialogs");
  app.log_theme("system theme");
  pf::window_show(app.win);
  if (dialog) {
    app.quit_after_dialog = true;
    app.dialog(strcmp(dialog, "save") == 0     ? pf::FileDialogKind::Save
               : strcmp(dialog, "folder") == 0 ? pf::FileDialogKind::Folder
                                               : pf::FileDialogKind::Open);
  }
  i32 code = pf::run();
  app.close();
  text::atlas_destroy(&app.atlas);
  text::font_unload(&app.font);
  for (u32 i = 0; i < IW_COUNT(kFallbacks); i++)
    if (app.fallback_ok[i]) text::font_unload(&app.fallbacks[i]);
  return code;
}

// Implementation files last (unity build), so OS headers stay out of the code above.
#include "gfx/raster.cpp"
#include "text/font.cpp"
#include "codec/inflate.cpp"
#include "codec/png.cpp"
#include "codec/jpeg.cpp"
#include "codec/image.cpp"
#include "text/glyph_atlas.cpp"
#include "gpu/gpu.cpp"
#include "gpu/gpu_cpu.cpp"
#include "base/base.cpp"
#if IW_OS_WINDOWS
#include "platform/platform_win32.cpp"
#elif IW_OS_LINUX
#include "platform/platform_x11.cpp"
#elif IW_OS_MACOS
#include "platform/platform_cocoa.mm"
#endif

namespace demo {
Slice<const u8> make_png(Arena& a, u32 w, u32 h) {
  Array<u8> px;
  px.resize(w * h * 4);
  for (u32 y = 0; y < h; y++)
    for (u32 x = 0; x < w; x++) {
      u8* p = px.data + (y * w + x) * 4;
      p[0] = (u8)(x * 255 / (w - 1));
      p[1] = (u8)(y * 255 / (h - 1));
      p[2] = 200;
      p[3] = 255;
    }
  return platform::util::png_encode_rgba(a, px.data, w, h, w * 4);
}

void sleep_ms(u32 ms) {
#if IW_OS_WINDOWS
  Sleep(ms);
#else
  usleep(ms * 1000);
#endif
}
}  // namespace demo
