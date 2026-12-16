// caption_compare.cpp: compares TitleBar's window buttons (ui/components/titlebar.h) with the
// system's, pixel by pixel. Built by build.bat release (build\release\caption_compare.exe).
//
// usage: caption_compare.exe [--out dir] [--no-maximized]
//
// For each case (light and dark; an active, an inactive and a maximized window) it creates a
// standard captioned window (WS_OVERLAPPEDWINDOW, per monitor DPI aware, so at the monitor's
// DPI; DWMWA_USE_IMMERSIVE_DARK_MODE for dark), captures it with PrintWindow
// (PW_RENDERFULLCONTENT: what DWM composes, the caption buttons included), finds its buttons
// (DWMWA_CAPTION_BUTTON_BOUNDS) and the caption's colors, then renders a TitleBar at the same DPI
// with the CPU rasterizer (ui::testing::Screen): the bar as tall as the system's caption, right
// edges aligned, in the caption's background and the active glyph's color (what an app gives the
// bar to look like the system's: Electron's titleBarOverlay color and symbolColor). The same for
// the buttons before (inkwell ui ghost buttons with inkwell icons, 46 px). Per button it reports the
// largest and the mean channel difference over the button's pixels and over its ink (the pixels
// where either side differs from the caption's background), and writes the crops (system, ours,
// the difference x4, one above the other) as PNG files to --out.
// Hover and pressed states need the real pointer over the system's buttons (no input is sent: the
// desktop may be shared), so those are checked against Chromium's values by the tests
// (tests/test_ui_titlebar.cpp). The maximized case maximizes the window for half a second.
//
// No input is synthesized and no window is activated: the windows are shown without activation and
// told their activation state with WM_NCACTIVATE.
#include "base/base.h"
#include "platform/platform_util.h"
#include "ui/testing.h"
#include "ui/components/titlebar.h"
#include "caption_compare_internal.h"

#include <stdio.h>
#include <string.h>

namespace cc {

using namespace iw;
using namespace iw::ui;

bool native_capture(bool dark, bool maximized, bool active, Native* out);

// Ours: a title bar of the system caption's height and colors, the window buttons of now or of
// before (ghost buttons with inkwell icons).
struct OursProps {
  Color bg, fg;
  f32 height = 0;
  bool before = false;
  bool operator==(const OursProps&) const = default;
};

Node* before_button(Str classes, IconId icon_id, Str label) {
  return div(classes, icon("size-4", icon_id))->role("button")->aria("label", label);
}

Node* Ours(const OursProps& p) {
  using namespace components;
  const platform::WindowFrame& f = use_window_frame();
  Str cls = fmt("h-[%gpx] border-b-0 bg-[#%02x%02x%02x] text-[#%02x%02x%02x]", (f64)p.height, p.bg.r, p.bg.g, p.bg.b,
                   p.fg.r, p.fg.g, p.fg.b);
  if (!p.before) return TitleBar({.classes = cls});
  // titlebar.h before the system's look (commit 8e56210).
  constexpr Str kButton = "inline-flex w-[46px] items-center justify-center outline-none";
  return div(components::detail::merge(kTitleBar, cls),
                div("ms-auto flex h-full shrink-0 items-stretch", before_button(kButton, icons::Minus, "Minimize"),
                       f.maximized ? before_button(kButton, icons::Copy, "Restore")
                                   : before_button(kButton, icons::Square, "Maximize"),
                       before_button(kButton, icons::X, "Close")));
}

// Ours rendered the size of the system's caption up to its buttons' right edge (device px).
bool render_ours(const Native& n, bool active, bool maximized, Color glyph, bool before, Image* out, RectI rects[3]) {
  f32 scale = (f32)n.dpi / 96;
  testing::ScreenOptions o = {
      .viewport = {(f32)n.buttons.x1 / scale, (f32)n.buttons.h() / scale}, .scale = scale, .pixels = true};
  testing::Screen s(o);
  platform::WindowFrame f;
  f.title_bar = platform::TitleBar::Custom;
  f.active = active;
  f.maximized = maximized;
  s.window_frame(f);
  s.mount(Ours, OursProps{n.caption, glyph, (f32)n.buttons.h() / scale, before});
  i32 w = n.buttons.x1, h = n.buttons.h();
  out->w = w;
  out->h = h;
  out->rgba.resize((usize)w * (usize)h * 4);
  if (!s.canvas->read_pixels({0, 0, w, h}, out->rgba.data)) return false;
  const Str labels[3] = {"Minimize", maximized ? Str("Restore") : Str("Maximize"), "Close"};
  for (u32 i = 0; i < 3; i++) {
    Element* b = s.query_by_role(testing::Role::Button, labels[i]);
    if (!b) return false;
    Rect r = s.box(b);
    rects[i] = {(i32)lroundf(r.x0 * scale), 0, (i32)lroundf(r.x1 * scale), h};
  }
  return true;
}

// System, ours, |difference| x4, stacked: the buttons' columns of each.
void write_crops(const char* dir, const char* name, const Native& n, const Image& ours) {
  i32 x0 = n.buttons.x0, w = n.buttons.w(), h = n.buttons.h();
  Image im;
  im.w = w;
  im.h = h * 3;
  im.rgba.resize((usize)w * (usize)h * 3 * 4);
  for (i32 y = 0; y < h; y++) {
    for (i32 x = 0; x < w; x++) {
      const u8* a = n.window.at(x0 + x, n.buttons.y0 + y);
      const u8* b = ours.at(x0 + x, y);
      u8* r0 = im.at(x, y);
      u8* r1 = im.at(x, h + y);
      u8* r2 = im.at(x, 2 * h + y);
      for (u32 c = 0; c < 3; c++) {
        r0[c] = a[c];
        r1[c] = b[c];
        r2[c] = (u8)min(255, abs((i32)a[c] - b[c]) * 4);
      }
      r0[3] = r1[3] = r2[3] = 255;
    }
  }
  ArenaScope scope(scratch());
  Slice<const u8> png = platform::util::png_encode_rgba(scratch(), im.rgba.data, (u32)im.w, (u32)im.h, (usize)im.w * 4);
  char path[512];
  snprintf(path, sizeof path, "%s\\%s.png", dir, name);
  if (FILE* f = fopen(path, "wb")) {
    fwrite(png.data, 1, png.len, f);
    fclose(f);
  }
}

}  // namespace cc

int main(int argc, char** argv) {
  using namespace iw;
  const char* out = ".";
  bool maximized_case = true;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) out = argv[++i];
    else if (strcmp(argv[i], "--no-maximized") == 0) maximized_case = false;
  }
  if (!platform::init()) return 1;
  const char* kStates[3] = {"active", "inactive", "maximized"};
  const char* kButtons[3] = {"minimize", "maximize", "close"};
  int failures = 0;
  for (int dark = 0; dark < 2; dark++) {
    Color glyph = {};
    for (int st = 0; st < (maximized_case ? 3 : 2); st++) {
      bool active = st != 1, maximized = st == 2;
      cc::Native n;
      if (!cc::native_capture(dark != 0, maximized, active, &n)) {
        printf("capture failed\n");
        return 1;
      }
      if (st == 0) glyph = n.glyph;  // the inactive window's glyphs are dimmed versions of it
      printf("%s %s: dpi %u, buttons %dx%d, caption #%02x%02x%02x, glyph #%02x%02x%02x\n", dark ? "dark" : "light", kStates[st],
             n.dpi, n.buttons.w(), n.buttons.h(), n.caption.r, n.caption.g, n.caption.b, n.glyph.r, n.glyph.g, n.glyph.b);
      for (int before = 1; before >= 0; before--) {
        cc::Image ours;
        RectI rects[3];
        if (!cc::render_ours(n, active, maximized, glyph, before != 0, &ours, rects)) {
          printf("  render failed\n");
          failures++;
          continue;
        }
        for (u32 b = 0; b < 3; b++) {
          cc::Diff d = cc::compare(n, ours, rects[b]);
          // The best alignment within 2 px: how much of the difference is placement.
          cc::Diff best = d;
          i32 bx = 0, by = 0;
          for (i32 dy = -2; dy <= 2; dy++)
            for (i32 dx = -2; dx <= 2; dx++) {
              cc::Diff s = cc::compare(n, ours, rects[b], dx, dy);
              if (s.ink_mean < best.ink_mean) best = s, bx = dx, by = dy;
            }
          printf("  %-6s %-8s %3dx%-3d max %3d mean %5.2f ink %5.1f (%u px) | shifted %+d,%+d: max %3d ink %5.1f\n",
                 before ? "before" : "after", kButtons[b], rects[b].w(), rects[b].h(), d.max, d.mean, d.ink_mean, d.ink, bx, by,
                 best.max, best.ink_mean);
        }
        char name[128];
        snprintf(name, sizeof name, "%s-%s-%s", dark ? "dark" : "light", kStates[st], before ? "before" : "after");
        cc::write_crops(out, name, n, ours);
      }
    }
  }
  return failures ? 1 : 0;
}

#include "gfx/raster.cpp"
#include "gfx/stroke.cpp"
#include "gfx/svg.cpp"
#include "text/font.cpp"
#include "text/fonts.cpp"
#include "text/glyph_atlas.cpp"
#include "text/linebreak.cpp"
#include "text/bidi.cpp"
#include "text/shape.cpp"
#include "text/text_layout.cpp"
#include "text/boundaries.cpp"
#include "text/text_block.cpp"
#include "ui/theme.cpp"
#include "ui/classes.cpp"
#include "ui/cascade.cpp"
#include "ui/layout.cpp"
#include "ui/tree.cpp"
#include "ui/testing.cpp"
#include "ui/paint.cpp"
#include "ui/events.cpp"
#include "ui/overlay.cpp"
#include "ui/icons.cpp"
#include "ui/anim.cpp"
#include "ui/gesture.cpp"
#include "ui/runtime.cpp"
#include "ui/a11y.cpp"
#include "ui/images.cpp"
#include "codec/inflate.cpp"
#include "codec/png.cpp"
#include "codec/jpeg.cpp"
#include "codec/image.cpp"
#include "ui/window.cpp"
#include "ui/text_edit.cpp"
#include "ui/text_input.cpp"
#include "ui/static_selection.cpp"
#include "ui/router.cpp"
#include "ui/virtual_list.cpp"
#include "gpu/gpu.cpp"
#include "gpu/gpu_cpu.cpp"
#include "base/base.cpp"
#include "platform/platform_win32.cpp"

// ---------------------------------------------------------------------------------------------
// The system's caption (windows.h from here on)

namespace cc {

LRESULT CALLBACK probe_proc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcW(h, m, w, l); }

void pump_ms(u32 ms) {
  u64 end = time_ns() + (u64)ms * 1000000;
  while (time_ns() < end) {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    Sleep(5);
  }
}

bool native_capture(bool dark, bool maximized, bool active, Native* out) {
  SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  static bool registered = false;
  HINSTANCE inst = GetModuleHandleW(nullptr);
  if (!registered) {
    WNDCLASSEXW wc = {sizeof wc};
    wc.lpfnWndProc = probe_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"IwCaptionCompare";
    if (!RegisterClassExW(&wc)) return false;
    registered = true;
  }
  HWND h = CreateWindowExW(0, L"IwCaptionCompare", L"", WS_OVERLAPPEDWINDOW, 200, 200, 900, 300, nullptr, nullptr, inst, nullptr);
  if (!h) return false;
  BOOL d = dark;
  DwmSetWindowAttribute(h, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &d, sizeof d);
  ShowWindow(h, maximized ? SW_MAXIMIZE : SW_SHOWNOACTIVATE);
  pump_ms(200);
  SendMessageW(h, WM_NCACTIVATE, active ? TRUE : FALSE, 0);
  pump_ms(400);
  DwmFlush();
  RECT wr = {}, cb = {};
  BOOL got_rect = GetWindowRect(h, &wr);
  HRESULT hr_cb = DwmGetWindowAttribute(h, DWMWA_CAPTION_BUTTON_BOUNDS, &cb, sizeof cb);
  u32 dpi = GetDpiForWindow(h);
  i32 w = wr.right - wr.left, ht = wr.bottom - wr.top;
  bool ok = false;
  if (got_rect && SUCCEEDED(hr_cb) && dpi > 0 && w > 0 && ht > 0) {
    out->dpi = dpi;
    HDC screen = GetDC(nullptr);
    HDC mem = screen ? CreateCompatibleDC(screen) : nullptr;
    BITMAPINFO bi = {};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -ht, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP bmp = mem ? CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    if (bmp && bits) {
      HGDIOBJ old = SelectObject(mem, bmp);
      if (PrintWindow(h, mem, PW_RENDERFULLCONTENT)) {
        GdiFlush();
        out->window.w = w;
        out->window.h = ht;
        out->window.rgba.resize((usize)w * (usize)ht * 4);
        const u8* src = (const u8*)bits;
        for (usize i = 0; i < (usize)w * (usize)ht; i++) {
          out->window.rgba[i * 4 + 0] = src[i * 4 + 2];
          out->window.rgba[i * 4 + 1] = src[i * 4 + 1];
          out->window.rgba[i * 4 + 2] = src[i * 4 + 0];
          out->window.rgba[i * 4 + 3] = 255;
        }
        ok = true;
      }
      SelectObject(mem, old);
    }
    if (bmp) DeleteObject(bmp);
    if (mem) DeleteDC(mem);
    if (screen) ReleaseDC(nullptr, screen);
  }
  DestroyWindow(h);
  pump_ms(50);
  if (!ok) return false;
  out->buttons = {cb.left, cb.top, cb.right, cb.bottom};
  // A maximized window's frame hangs off the monitor: its buttons center in the visible rows,
  // which an app that draws its own bar fills from the client's top.
  if (maximized) {
    MONITORINFO mi = {sizeof mi};
    if (GetMonitorInfoW(MonitorFromRect(&wr, MONITOR_DEFAULTTONEAREST), &mi))
      out->buttons.y0 = max(out->buttons.y0, (i32)(mi.rcWork.top - wr.top));
  }
  return sample_caption_colors(out);
}

}  // namespace cc
#include "text/native_shape.cpp"
