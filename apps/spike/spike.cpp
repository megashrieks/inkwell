// Phase 0 spike: one window, 100k batched rounded rects and glyph atlas text through gpu::Backend.
//
//   spike                    Interactive. Tab switches scenes, Space animates the rects, V toggles
//                            vsync, H toggles the HUD, Esc quits. Hovering a rect redraws only the
//                            regions it damaged.
//   spike --bench out.json [--launch-qpc ticks]
//                            Measures startup, frame and text costs, writes JSON and exits.
//                            ticks: QueryPerformanceCounter value the launcher read just before
//                            starting the process, so startup includes the OS loader.
//   spike --mem-report out.txt
//                            Where the memory goes (perf/memory.h): what each startup step added
//                            (the GPU driver's steps included) and 6 idle seconds, then the process
//                            split by what holds the pages, and the GPU memory. Writes it and exits.
//   --gl                     OpenGL instead of Direct3D 11 (created on the main thread after the
//                            first frame: the Intel GL driver crashes when loaded on another thread).
//   --warp                   Direct3D 11 on the software rasterizer (WARP).
//   --cpu                    The CPU rasterizer only.
//   --no-hud                 Starts without the HUD (startup measurements: the HUD names the backend,
//                            so it changes when the GPU takes over).
//   --no-render-thread       Direct3D 11 renders and presents on the UI thread instead of a render
//                            thread of its own (gpu::SurfaceOptions::render_thread).
//   --driver-threads         Direct3D 11 with the driver's worker threads: more memory, shorter
//   --no-driver-threads      frames on the thread that renders. By default only with
//                            --no-render-thread (gpu::DriverThreads::Auto).
//
// Startup (gpu::Surface, gpu/surface.h): the Direct3D 11 device (driver loading, the slow part) is
// created on a worker thread started right after the window. Meanwhile the main thread loads fonts
// and draws the first frame with the CPU rasterizer (GDI present), shows it and activates the
// window. When the device is ready the worker posts to the main thread, which creates the swap
// chain and switches backends; the GPU redraws the same pixels (backend parity tests), so nothing
// visibly changes.
//
// Unity build: the implementation files are included at the end, so windows.h never reaches the
// app code.
#include "base/base.h"
#include "gpu/gpu.h"
#include "gpu/surface.h"
#include "perf/memory.h"
#include "platform/platform.h"
#include "text/glyph_atlas.h"

#include <stdio.h>
#include <stdlib.h>

namespace spike {
using namespace iw;
namespace pf = iw::platform;

constexpr u32 kItems = 100000;
constexpr i32 kCell = 64;   // culling and hit testing grid cell, device px
constexpr f32 kFringe = 2;  // device px a rect quad may touch outside its rect (antialiasing)
constexpr i32 kAtlasSize = 2048;
constexpr Color kBackground = rgb(0x14161B);
constexpr Color kText = rgb(0xE6E8EB);
constexpr Color kDim = rgb(0x8B93A1);
constexpr f32 kTextSizes[] = {11, 13, 15, 20, 28, 40};
constexpr f32 kHudPx = 13;
constexpr Str kSample = "The quick brown fox jumps over the lazy dog. 0123456789 (){}[] &%$#@!?";
// Spike only: font discovery and fallback come in phase 2.
#if IW_OS_WINDOWS
constexpr Str kUiFont = "C:/Windows/Fonts/segoeui.ttf", kMonoFont = "C:/Windows/Fonts/consola.ttf";
constexpr Str kUiName = "Segoe UI", kMonoName = "Consolas";
#elif IW_OS_MACOS
constexpr Str kUiFont = "/System/Library/Fonts/Supplemental/Arial.ttf";
constexpr Str kMonoFont = "/System/Library/Fonts/Supplemental/Courier New.ttf";
constexpr Str kUiName = "Arial", kMonoName = "Courier New";
#else
constexpr Str kUiFont = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";
constexpr Str kMonoFont = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf";
constexpr Str kUiName = "DejaVu Sans", kMonoName = "DejaVu Sans Mono";
#endif
constexpr Str kSampleIntl = "Ünïcödé àéîõü ÀÉÎÕÜ ñ ç ß ½ € “double” ‘single’ …";

struct Item {
  V2 pos;      // top-left corner, normalized window coordinates
  V2 vel;      // normalized units per second
  f32 size;    // width, logical px
  f32 aspect;  // height / width
  f32 round;   // corner radius as a fraction of the shorter side
  Color color;
};

enum class Scene : u8 { Rects, Text };

IW_INLINE Rect rectf(RectI r) { return {(f32)r.x0, (f32)r.y0, (f32)r.x1, (f32)r.y1}; }
// Device pixels a quad drawn for r can touch.
IW_INLINE RectI cover(Rect r) { return rect_cover(inset(r, -kFringe)); }

bool touches(Slice<const RectI> damage, Rect r) {
  RectI c = cover(r);
  for (RectI d : damage)
    if (overlaps(d, c)) return true;
  return false;
}

template<typename F> void each_line(Str s, F&& f) {
  usize start = 0;
  for (usize i = 0; i <= s.len(); i++) {
    if (i < s.len() && s[i] != '\n') continue;
    f(sub(s, start, i - start));
    start = i + 1;
  }
}

f32 ascent(const text::Font& f, f32 px) { return (f32)f.ascender * text::font_scale(f, px); }
f32 line_height(const text::Font& f, f32 px) {
  return (f32)(f.ascender - f.descender + f.line_gap) * text::font_scale(f, px);
}

f32 text_width(const text::Font& f, f32 px, Str s) {
  f32 k = text::font_scale(f, px), w = 0;
  for (usize i = 0; i < s.len();) {
    u32 cp;
    i += utf8_decode(s.ptr + i, s.len() - i, &cp);
    w += (f32)text::font_advance(f, text::font_glyph(f, cp)) * k;
  }
  return w;
}

struct Spike final : pf::App {
  pf::Window* win = nullptr;
  gpu::Surface* surface = nullptr;  // the backend: the CPU rasterizer until the GPU takes over
  gpu::DrawList dl;
  V2i size;  // device px
  f32 scale = 1;

  text::Font ui, mono;  // spike only: font discovery and fallback come in phase 2
  text::GlyphAtlas atlas;  // owns its texture (atlas_upload)

  bool rects_ready = false;  // the 100k items and their grid exist (built on first use)
  Array<Item> items;
  Array<Rect> rects;  // device rect of each item
  // Uniform grid over the window: the items whose quads can touch each cell, in paint order.
  i32 cols = 0, rows = 0;
  Array<u32> cell_start;  // cols * rows + 1 offsets into cell_items
  Array<u32> cell_items;
  Array<u64> marks;  // culling: one bit per item, all zero between frames

  Scene scene = Scene::Text;  // what an editor starts with: text and a few rects
  bool animating = false;
  bool vsync = true;
  bool show_hud = true;
  bool benching = false;  // the benchmark drives frames itself
  i32 hovered = -1;
  u64 anim_t = 0;
  bool full = true;     // the next frame redraws everything
  Array<RectI> damage;  // device px, for the next frame

  char hud[640] = {};  // HUD text: stats of the previous frame
  u32 hud_len = 0;
  Rect hud_rect;
  f64 build_ms = 0;  // CPU time of the last frame before render: scene update, culling, draw list
  u64 last_frame_at = 0;
  f64 interval_ms = 0;
  struct FrameCost {
    f64 build = 0, upload = 0, render_cpu = 0, swap = 0;
  };
  FrameCost first_frame;  // startup analysis
  u32 frame_count = 0;

  // Rarely touched, after the fields every frame uses (their offsets stay those of the spike
  // without a render thread).
  text::AtlasRecovery atlas_recovery;  // the atlas textures a render thread could not create
  // Frames and samples running: a window message answered while the render thread waits (a close)
  // must not destroy the backend they hold. close() waits for the last (close_pending).
  u32 busy = 0;
  bool close_pending = false;

  // ---------------------------------------------------------------------------------------------
  // Scene

  // The 100k-rect scene is built on first use, so startup pays only for what the first frame shows.
  void ensure_rects() {
    if (rects_ready) return;
    rects_ready = true;
    generate();
    layout_rects();
    build_grid();
  }

  void generate() {
    static const u32 kPalette[] = {0x5B8DEF, 0xE5636A, 0x46B98C, 0xF2B544, 0xA77BEB, 0x4CC3D9, 0xEF8B4F, 0x8FA1B3};
    Rng rng;
    items.resize(kItems);
    for (Item& it : items) {
      it.pos = {rng.unit(), rng.unit()};
      f32 speed = rng.range(0.02f, 0.12f), angle = rng.range(0.0f, 6.2831853f);
      it.vel = {cosf(angle) * speed, sinf(angle) * speed};
      it.size = rng.range(4.0f, 20.0f);
      it.aspect = rng.range(0.5f, 2.0f);
      it.round = rng.range(0.0f, 0.5f);
      it.color = with_alpha(rgb(kPalette[rng.below((u32)IW_COUNT(kPalette))]), rng.range(0.55f, 1.0f));
    }
    rects.resize(kItems);
    marks.resize((kItems + 63) / 64);
    dl.quads.reserve(kItems + 4096);
  }

  void layout_rects() {
    f32 w = (f32)size.x, h = (f32)size.y;
    for (u32 i = 0; i < items.len; i++) {
      const Item& it = items[i];
      f32 x = it.pos.x * w, y = it.pos.y * h, s = it.size * scale;
      rects[i] = {x, y, x + s, y + s * it.aspect};
    }
  }

  // Grid cells overlapping r (device px), clamped to the window. Empty when r is off screen.
  RectI cell_range(RectI r) const {
    r = intersect(r, RectI{0, 0, size.x, size.y});
    if (r.empty()) return {};
    return {r.x0 / kCell, r.y0 / kCell, (r.x1 - 1) / kCell + 1, (r.y1 - 1) / kCell + 1};
  }

  // Counting sort of the items into cells: two passes, no per-cell allocation.
  void build_grid() {
    cols = max(1, (size.x + kCell - 1) / kCell);
    rows = max(1, (size.y + kCell - 1) / kCell);
    u32 cells = (u32)(cols * rows);
    cell_start.clear();
    cell_start.resize(cells + 1);
    for (u32 i = 0; i < items.len; i++) {
      RectI c = cell_range(cover(rects[i]));
      for (i32 y = c.y0; y < c.y1; y++)
        for (i32 x = c.x0; x < c.x1; x++) cell_start[(u32)(y * cols + x) + 1]++;
    }
    for (u32 c = 0; c < cells; c++) cell_start[c + 1] += cell_start[c];
    cell_items.clear();
    cell_items.push_uninit(cell_start[cells]);
    ArenaScope scope(scratch());
    u32* cursor = arena_array<u32>(scratch(), cells);
    memcpy(cursor, cell_start.data, cells * sizeof(u32));
    for (u32 i = 0; i < items.len; i++) {
      RectI c = cell_range(cover(rects[i]));
      for (i32 y = c.y0; y < c.y1; y++)
        for (i32 x = c.x0; x < c.x1; x++) cell_items[cursor[y * cols + x]++] = i;
    }
  }

  // Topmost item under p (device px), -1 for none.
  i32 hit(V2 p) const {
    if (cell_start.empty() || !(p.x >= 0 && p.y >= 0 && p.x < (f32)size.x && p.y < (f32)size.y)) return -1;
    u32 c = (u32)((i32)p.y / kCell * cols + (i32)p.x / kCell);
    for (u32 j = cell_start[c + 1]; j > cell_start[c]; j--) {
      u32 i = cell_items[j - 1];
      if (rects[i].contains(p)) return (i32)i;
    }
    return -1;
  }

  void step_animation(u64 now) {
    f32 dt = min((f32)((f64)(now - anim_t) * 1e-9), 0.05f);
    anim_t = now;
    for (Item& it : items) {
      it.pos += it.vel * dt;
      if (it.pos.x < 0 || it.pos.x > 1) {
        it.pos.x = it.pos.x < 0 ? -it.pos.x : 2 - it.pos.x;
        it.vel.x = -it.vel.x;
      }
      if (it.pos.y < 0 || it.pos.y > 1) {
        it.pos.y = it.pos.y < 0 ? -it.pos.y : 2 - it.pos.y;
        it.vel.y = -it.vel.y;
      }
    }
    layout_rects();
  }

  // ---------------------------------------------------------------------------------------------
  // State changes

  void invalidate() {
    full = true;
    if (win) pf::window_request_frame(win);
  }

  void damage_item(i32 i) {
    if (i >= 0) damage.push(cover(rects[(u32)i]));
  }

  void set_hover(i32 i) {
    if (i == hovered) return;
    damage_item(hovered);
    damage_item(i);
    hovered = i;
    if (win) pf::window_request_frame(win);
  }

  void resized() {
    size = pf::window_size_px(win);
    scale = pf::window_scale(win);
    gpu::surface_resize(surface, size);
    if (rects_ready) {
      layout_rects();
      build_grid();
    }
    hovered = -1;
    hud_len = 0;  // laid out again at the new size and scale
    invalidate();
  }

  void set_animating(bool on) {
    if (on == animating) return;
    animating = on;
    hovered = -1;
    if (on) anim_t = time_ns();
    else build_grid();  // the grid is stale while items move
    invalidate();
  }

  void toggle_hud() {
    if (show_hud && hud_len) damage.push(cover(hud_rect));
    show_hud = !show_hud;
    hud_len = 0;
    if (win) pf::window_request_frame(win);
  }

  // ---------------------------------------------------------------------------------------------
  // Backends (gpu::Surface: the CPU rasterizer draws the first frames, then the GPU takes over)

  gpu::Backend* backend() const { return surface ? surface->backend : nullptr; }

  // Another backend took over and draws everything again. Textures are per backend: the atlas
  // creates its texture again on the next upload (with every texel in use).
  void backend_changed() {
    text::atlas_drop_texture(&atlas);
    hud_len = 0;  // the HUD names the backend
    invalidate();
  }

  void hold() { busy++; }
  void let_go() {
    if (--busy || !close_pending) return;
    close_pending = false;
    close();
  }

  void close() {
    if (!win) return;
    if (busy) {
      close_pending = true;
      return;
    }
    gpu::surface_destroy(surface);  // the GL context goes before its window
    surface = nullptr;
    pf::window_destroy(win);
    win = nullptr;
  }

  void shutdown() {
    close();
    text::atlas_destroy(&atlas);
    text::font_unload(&ui);
    text::font_unload(&mono);
  }
  void on_event(pf::Window*, const pf::Event& e) override {
    switch (e.kind) {
      case pf::EventKind::Close:
        close();
        break;
      case pf::EventKind::KeyDown:
        if (e.repeat) break;
        if (e.key == pf::Key::Escape) {
          close();
        } else if (e.key == pf::Key::Tab) {
          set_animating(false);
          scene = scene == Scene::Rects ? Scene::Text : Scene::Rects;
          if (scene == Scene::Rects) ensure_rects();
          hovered = -1;
          invalidate();
        } else if (e.key == pf::Key::Space && scene == Scene::Rects) {
          set_animating(!animating);
        } else if (e.key == pf::Key::V) {
          vsync = !vsync;
          gpu::surface_set_vsync(surface, vsync);
          invalidate();  // the buffers may be new; the HUD shows the change
        } else if (e.key == pf::Key::H) {
          toggle_hud();
        }
        break;
      case pf::EventKind::MouseMove:  // the benchmark drives hover itself
        if (scene == Scene::Rects && !animating && !benching) set_hover(hit(e.pos * scale));
        break;
      case pf::EventKind::MouseLeave:
        if (!benching) set_hover(-1);
        break;
      case pf::EventKind::Resize:
      case pf::EventKind::Scale:
        resized();
        break;
      case pf::EventKind::Expose:
        invalidate();
        break;
      default:
        break;
    }
  }

  // A render thread with the last frame still on its way to the screen: its ready callback
  // requests this frame again.
  void on_frame(pf::Window*) override {
    if (surface && !benching && backend()->ready()) frame();
  }

  // ---------------------------------------------------------------------------------------------
  // Frame

  void frame() {
    if (!surface) return;
    hold();
    // Atlas textures a render thread could not create after all: polled only while the backend
    // reports one or a recovery wait runs (other frames read two flags), before the frame's build
    // starts (build_ms times the build alone).
    if ((!backend()->texture_failures_pending() && !atlas_recovery.retry_at) || recover_atlas()) frame_body<true>();
    else frame_body<false>();
    let_go();
  }

  // Created again (at once, then after a growing wait; frames follow until then), everything drawn
  // again. False while the wait runs: this frame does not upload the atlas.
  bool recover_atlas() {
    u64 now = time_ns();
    while (gpu::Texture t = backend()->texture_failed())
      if (text::atlas_texture_failed(&atlas, &atlas_recovery, backend(), t, now)) full = true;
    bool recovered;
    bool upload = text::atlas_may_upload(&atlas_recovery, now, &recovered);
    if (recovered) full = true;
    if (!upload) pf::window_request_frame(win);
    return upload;
  }

  // Upload: the atlas goes to its texture (no recovery wait runs).
  template<bool Upload> void frame_body() {
    u64 t0 = time_ns();
    if (last_frame_at) interval_ms = (f64)(t0 - last_frame_at) * 1e-6;
    last_frame_at = t0;
    if (animating) {
      step_animation(t0);
      full = true;
      pf::window_request_frame(win);
    }
    if (show_hud) update_hud();

    RectI screen = {0, 0, size.x, size.y};
    RectI rects_out[gpu::kMaxDamageRects];
    u32 n = full ? 0 : gpu::merge_damage(damage.slice(), screen, rects_out, gpu::kMaxDamageRects);
    i64 area = 0;
    for (u32 i = 0; i < n; i++) area += rects_out[i].area();
    // Past half the window culling saves little, and every damage rect costs a pass over all batches.
    if (full || area * 2 >= screen.area()) {
      rects_out[0] = screen;
      n = 1;
    }
    full = false;
    damage.clear();
    if (screen.empty()) return;

    Slice<const RectI> d(rects_out, n);
    // The atlas texture exists before quads name it. Growing or evicting glyphs this frame already
    // used means building the frame again (once).
    text::atlas_begin_frame(&atlas);
    upload_atlas<Upload>();
    build(d);
    if (atlas.redraw) {
      text::atlas_begin_frame(&atlas);
      upload_atlas<Upload>();
      build(d);
      if (atlas.redraw) log_info("spike: one frame of text does not fit in the glyph atlas");
    }
    u64 t1 = time_ns();
    upload_atlas<Upload>();
    build_ms = ms_since(t0);
    backend()->submit(dl);  // a render thread takes dl's buffers
    backend()->flush();
    if (frame_count++ == 0) {
      const gpu::Stats& st = backend()->stats();
      first_frame = {.build = (f64)(t1 - t0) * 1e-6, .upload = build_ms - (f64)(t1 - t0) * 1e-6, .render_cpu = st.cpu_ms,
                     .swap = st.swap_ms};
    }
    gpu::surface_check(surface);
  }

  u32 format_hud(char* out, usize cap) {
    const gpu::Stats& st = backend()->stats();
    Str name = backend()->name(), device = backend()->device();
    char gpu_ms[24] = "n/a";
    if (st.gpu_ms >= 0) snprintf(gpu_ms, sizeof gpu_ms, "%.2f ms", st.gpu_ms);
    char interval[40] = "";
    if (animating) snprintf(interval, sizeof interval, "  interval %.1f ms", interval_ms);
    int n = snprintf(out, cap,
                     "%.*s\n%.*s\n"
                     "%d x %d px  scale %.2f  vsync %s  glyphs rasterized %u\n"
                     "build %.2f ms  render %.2f ms  swap %.2f ms  gpu %s%s\n"
                     "quads %u  batches %u  draws %u  damage %u rects  %.3f Mpx\n"
                     "Tab scene  Space animate  V vsync  H hud  Esc quit",
                     (int)name.len(), name.ptr, (int)device.len(), device.ptr, size.x, size.y, (f64)scale,
                     vsync ? "on" : "off", atlas.rasterized, build_ms, st.cpu_ms, st.swap_ms, gpu_ms, interval,
                     st.quads, st.batches, st.draw_calls, st.damage_rects, (f64)st.damage_px * 1e-6);
    return n <= 0 ? 0 : (u32)min((usize)n, cap - 1);
  }

  // A changed HUD text damages its old and new rects. It never requests frames: it shows the
  // stats of the previous frame whenever something else causes one, so idle stays idle.
  void update_hud() {
    char next[sizeof hud];
    u32 n = format_hud(next, sizeof next);
    if (n == hud_len && memcmp(next, hud, n) == 0) return;
    if (hud_len) damage.push(cover(hud_rect));
    memcpy(hud, next, n);
    hud_len = n;
    f32 px = kHudPx * scale, pad = 8 * scale, margin = roundf(12 * scale), w = 0;
    u32 lines = 0;
    each_line(Str(hud, hud_len), [&](Str line) {
      w = max(w, text_width(mono, px, line));
      lines++;
    });
    f32 h = (f32)lines * line_height(mono, px) + 2 * pad;
    hud_rect = {margin, (f32)size.y - margin - h, margin + w + 2 * pad, (f32)size.y - margin};
    damage.push(cover(hud_rect));
  }

  void build(Slice<const RectI> d) {
    dl.reset();
    dl.clear = kBackground;
    dl.damage.append(d.data, (u32)d.len);
    if (scene == Scene::Rects) build_rects(d);
    else build_text(d);
    if (show_hud && hud_len && touches(d, hud_rect)) draw_hud();
  }

  void emit_item(u32 i) {
    const Item& it = items[i];
    Rect r = rects[i];
    gpu::Quad& q = dl.rounded(r, it.color, it.round * min(r.w(), r.h()));
    if ((i32)i == hovered) {
      q.border = gpu::fx(2 * scale);
      q.border_color = rgb(0xFFFFFF);
    }
  }

  void build_rects(Slice<const RectI> d) {
    if (d.len == 1 && d[0] == RectI{0, 0, size.x, size.y}) {
      for (u32 i = 0; i < items.len; i++) emit_item(i);
      return;
    }
    // Mark the items whose quads touch a damage rect (grid lookup), then emit them in paint order
    // by scanning the bitset: a hover frame emits a few dozen quads instead of 100k.
    u64* bits = marks.data;
    u32 lo = marks.len, hi = 0;
    for (RectI r : d) {
      Rect grown = inset(rectf(r), -kFringe);
      RectI c = cell_range(r);
      for (i32 y = c.y0; y < c.y1; y++) {
        for (i32 x = c.x0; x < c.x1; x++) {
          u32 cell = (u32)(y * cols + x);
          for (u32 j = cell_start[cell]; j < cell_start[cell + 1]; j++) {
            u32 i = cell_items[j];
            if (!overlaps(rects[i], grown)) continue;
            bits[i >> 6] |= 1ull << (i & 63);
            lo = min(lo, i >> 6);
            hi = max(hi, (i >> 6) + 1);
          }
        }
      }
    }
    for (u32 w = lo; w < hi; w++) {
      u64 m = bits[w];
      bits[w] = 0;
      for (; m; m &= m - 1) emit_item((w << 6) | ctz64(m));
    }
  }

  void build_text(Slice<const RectI> d) {
    f32 m = roundf(24 * scale);
    Rect area = {m, m, (f32)size.x - m, (f32)size.y - m};
    // Atlas preview: its top-left corner at one texel per device px.
    f32 side = floorf(min((f32)atlas.size, min((f32)size.x * 0.4f, (f32)size.y - 2 * m)));
    if (side >= 64) {
      Rect pv = rect_xywh((f32)size.x - m - side, m, side, side);
      area.x1 = pv.x0 - m;
      if (touches(d, pv)) {
        dl.rect(pv, rgb(0x000000));
        dl.glyph(pv, {0, 0, (i32)side, (i32)side}, kText, atlas.texture);
      }
    }
    if (area.empty()) return;

    dl.clip = dl.add_clip(area);
    const text::Font* fonts[] = {&ui, &mono};
    const Str names[] = {kUiName, kMonoName};
    f32 y = area.y0;
    for (u32 fi = 0; fi < 2 && y < area.y1; fi++) {
      const text::Font& f = *fonts[fi];
      f32 hp = kHudPx * scale, hh = line_height(mono, hp);
      if (touches(d, {area.x0, y, area.x1, y + hh}))
        draw_text(mono, hp, area.x0, y + ascent(mono, hp), names[fi], kDim, area.x1);
      y += hh * 1.5f;
      for (f32 size_px : kTextSizes) {
        f32 px = size_px * scale, lh = line_height(f, px);
        if (y >= area.y1) break;
        if (touches(d, {area.x0, y, area.x1, y + lh})) {
          f32 base = y + ascent(f, px);
          char label[8];
          snprintf(label, sizeof label, "%g", (f64)size_px);
          draw_text(mono, 11 * scale, area.x0, base, cstr(label), kDim, area.x1);
          f32 x = draw_text(f, px, area.x0 + 32 * scale, base, kSample, kText, area.x1);
          draw_text(f, px, x + px, base, kSampleIntl, rgb(0xA5B4FC), area.x1);
        }
        y += lh;
      }
      y += 16 * scale;
    }
    dl.clip = 0;
  }

  void draw_hud() {
    f32 px = kHudPx * scale, pad = 8 * scale, lh = line_height(mono, px);
    dl.rounded(hud_rect, rgba(0x0B0D12E0), 6 * scale);
    f32 y = hud_rect.y0 + pad + ascent(mono, px);
    each_line(Str(hud, hud_len), [&](Str line) {
      draw_text(mono, px, hud_rect.x0 + pad, y, line, kText);
      y += lh;
    });
  }

  // Draws s with its baseline at y (device px), stopping once the pen passes limit. Returns the
  // pen x. Glyphs that make the atlas grow or evict set atlas.redraw (the frame is built again).
  f32 draw_text(const text::Font& f, f32 px, f32 x, f32 y, Str s, Color c, f32 limit = 1e30f) {
    f32 k = text::font_scale(f, px), by = roundf(y);
    u32 style = text::glyph_style(0, c);  // coverage correction for the text color
    for (usize i = 0; i < s.len() && x < limit;) {
      u32 cp;
      i += utf8_decode(s.ptr + i, s.len() - i, &cp);
      u16 g = text::font_glyph(f, cp);
      u32 sub;
      i32 ix = text::pen_snap(x, &sub);
      text::GlyphBitmap b;
      text::atlas_glyph(&atlas, f, g, px, sub, &b, style);
      if (b.w) dl.glyph(text::glyph_rect(b, (f32)ix, by), text::glyph_texels(b), c, atlas.texture);
      x += (f32)text::font_advance(f, g) * k;
    }
    return x;
  }

  template<bool Upload> void upload_atlas() {
    if constexpr (Upload) text::atlas_upload(&atlas, backend());
  }
};

// -----------------------------------------------------------------------------------------------
// Benchmark

struct Summary {
  f64 median = 0, p95 = 0, min = 0, max = 0, mean = 0;
};

Summary summarize(Array<f64>& v) {
  Summary s;
  if (v.empty()) return s;
  for (u32 i = 1; i < v.len; i++) {  // insertion sort: a few hundred samples
    f64 x = v[i];
    u32 j = i;
    for (; j > 0 && v[j - 1] > x; j--) v[j] = v[j - 1];
    v[j] = x;
  }
  u32 n = v.len;
  f64 sum = 0;
  for (f64 x : v) sum += x;
  s.median = n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) * 0.5;
  s.p95 = v[(u32)ceil(0.95 * n) - 1];  // nearest rank
  s.min = v[0];
  s.max = v[n - 1];
  s.mean = sum / n;
  return s;
}

void json_str(String& o, Str s) {
  o.append('"');
  for (char c : s) {
    if (c == '"' || c == '\\') {
      o.append('\\');
      o.append(c);
    } else if ((u8)c < 0x20) {
      o.appendf("\\u%04x", (u32)(u8)c);
    } else {
      o.append(c);
    }
  }
  o.append('"');
}

void json_summary(String& o, const char* key, Array<f64>& v) {
  Summary s = summarize(v);
  o.appendf("\"%s\": {\"median\": %.4f, \"p95\": %.4f, \"min\": %.4f, \"max\": %.4f, \"mean\": %.4f, \"n\": %u}", key,
            s.median, s.p95, s.min, s.max, s.mean, v.len);
}

struct Samples {
  Array<f64> total, ui, build, cpu, gpu, swap, quads, damage_kpx;
};

void json_samples(String& o, const char* key, Samples& s) {
  o.appendf("  \"%s\": {\n    ", key);
  json_summary(o, "total_ms", s.total);
  o.append(",\n    ");
  json_summary(o, "ui_ms", s.ui);
  o.append(",\n    ");
  json_summary(o, "build_ms", s.build);
  o.append(",\n    ");
  json_summary(o, "render_cpu_ms", s.cpu);
  o.append(",\n    ");
  json_summary(o, "gpu_ms", s.gpu);
  o.append(",\n    ");
  json_summary(o, "swap_ms", s.swap);
  o.append(",\n    ");
  json_summary(o, "quads", s.quads);
  o.append(",\n    ");
  json_summary(o, "damage_kpx", s.damage_kpx);
  o.append("\n  }");
}

// One benchmark frame: build, render, wait for the GPU so its time is known. ui: the frame's time on
// the UI thread (total less the wait for the GPU).
void sample(Spike& app, Samples& s, bool record) {
  if (!app.surface) return;
  app.hold();  // a close answered meanwhile waits for the sample
  u64 t0 = time_ns();
  app.frame();
  f64 ui = ms_since(t0);
  app.backend()->finish();
  if (!record) return app.let_go();
  const gpu::Stats& st = app.backend()->stats();
  s.total.push(ms_since(t0));
  s.ui.push(ui);
  s.build.push(app.build_ms);
  s.cpu.push(st.cpu_ms);
  s.swap.push(st.swap_ms);
  if (st.gpu_ms >= 0) s.gpu.push(st.gpu_ms);
  s.quads.push((f64)st.quads);
  s.damage_kpx.push((f64)st.damage_px * 1e-3);
  app.let_go();
}

struct Startup {
  u64 launch = 0;     // launcher clock reading just before CreateProcess (0 = not given)
  u64 process = 0;    // process creation
  u64 main = 0;       // main entered
  u64 shown = 0;      // first frame on the window, window uncloaked
  u64 gpu_ready = 0;  // the worker finished the Direct3D 11 device (0: none)
  u64 gpu_frame = 0;  // the GPU backend finished its first frame (benchmark only: waiting costs time)
  const char* names[12] = {};
  f64 ms[12] = {};
  pf::MemoryUsage mem[12];  // after each phase
  u32 phases = 0;
};

f64 ms_between(u64 a, u64 b) { return (f64)(i64)(b - a) * 1e-6; }

f64 layout_ns_per_char(Spike& app, Str s) {
  u32 chars = 0;
  for (usize i = 0; i < s.len(); chars++) {
    u32 cp;
    i += utf8_decode(s.ptr + i, s.len() - i, &cp);
  }
  f32 px = 15 * app.scale;
  app.dl.reset();
  app.draw_text(app.ui, px, 0, 100, s, kText);  // rasterize once, the loop measures cached text
  constexpr u32 kRuns = 2000;
  u64 t0 = time_ns();
  for (u32 i = 0; i < kRuns; i++) {
    app.dl.quads.clear();
    app.draw_text(app.ui, px, 0, 100, s, kText);
  }
  return (f64)(time_ns() - t0) / ((f64)kRuns * chars);
}

i32 run_bench(Spike& app, const char* path, const Startup& su) {
  app.benching = true;
  if (!app.surface) return 1;
  if (app.show_hud) app.toggle_hud();
  app.vsync = false;
  gpu::surface_set_vsync(app.surface, false);
  app.ensure_rects();
  app.scene = Scene::Rects;
  auto alive = [&] { return pf::pump() && app.surface; };

  // 1. Every rect redrawn: 100k quads built, uploaded and drawn.
  Samples full;
  for (u32 i = 0; i < 110 && alive(); i++) {
    app.full = true;
    sample(app, full, i >= 10);
  }

  // 2. Hover: the damage of two rects redrawn (grid culling, scissored damage rects).
  Samples hover;
  Rng rng;
  rng.state = 7;
  for (u32 i = 0, done = 0; done < 220 && i < 100000 && alive(); i++) {
    Rect r = app.rects[rng.below(kItems)];
    i32 h = app.hit({(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f});
    if (h == app.hovered) continue;
    app.set_hover(h);
    sample(app, hover, done++ >= 20);
  }
  if (!app.surface) return 1;

  // 3. Text: the first frame rasterizes every glyph, later frames hit the cache.
  app.set_hover(-1);
  app.scene = Scene::Text;
  text::atlas_clear(&app.atlas);
  u32 glyphs0 = app.atlas.rasterized;
  u64 raster0 = app.atlas.raster_ns;
  app.full = true;
  u64 t0 = time_ns();
  app.hold();
  app.frame();
  app.backend()->finish();
  f64 text_first_ms = ms_since(t0), text_first_build = app.build_ms;
  u32 text_glyphs = app.atlas.rasterized - glyphs0, text_quads = app.backend()->stats().quads;
  app.let_go();
  if (!app.surface) return 1;
  f64 text_raster_ms = (f64)(app.atlas.raster_ns - raster0) * 1e-6;
  Samples text_full;
  for (u32 i = 0; i < 110 && alive(); i++) {
    app.full = true;
    sample(app, text_full, i >= 10);
  }
  if (!app.surface) return 1;

  // 4. Glyph rasterization: printable ASCII at every size and pen phase, both fonts.
  text::atlas_clear(&app.atlas);
  glyphs0 = app.atlas.rasterized;
  raster0 = app.atlas.raster_ns;
  u32 clears0 = app.atlas.clears;
  const text::Font* fonts[] = {&app.ui, &app.mono};
  t0 = time_ns();
  for (const text::Font* f : fonts) {
    for (f32 px : kTextSizes) {
      for (u32 cp = 33; cp < 127; cp++) {
        u16 g = text::font_glyph(*f, cp);
        for (u32 sub = 0; sub < text::kSubpixel; sub++) {
          text::GlyphBitmap b;
          if (text::atlas_glyph(&app.atlas, *f, g, px * app.scale, sub, &b)) continue;
          text::atlas_clear(&app.atlas);
          (void)text::atlas_glyph(&app.atlas, *f, g, px * app.scale, sub, &b);
        }
      }
    }
  }
  f64 raster_wall_ms = ms_since(t0);
  u32 raster_glyphs = app.atlas.rasterized - glyphs0, raster_clears = app.atlas.clears - clears0;
  f64 raster_ms = (f64)(app.atlas.raster_ns - raster0) * 1e-6;
  text::atlas_clear(&app.atlas);
  app.atlas.dirty = {};

  // 5. Text layout with cached glyphs: UTF-8 decode, cmap, advance, cache lookup, quad.
  f64 layout_ascii = layout_ns_per_char(app, kSample), layout_intl = layout_ns_per_char(app, kSampleIntl);

  String o;
  o.append("{\n  \"gpu\": {\"name\": ");
  json_str(o, app.backend()->name());
  o.append(", \"device\": ");
  json_str(o, app.backend()->device());
  o.append("},\n");
  o.appendf("  \"window\": {\"width\": %d, \"height\": %d, \"scale\": %.2f},\n", app.size.x, app.size.y,
            (f64)app.scale);
  o.append("  \"startup_ms\": {");
  if (su.launch) o.appendf("\"launch_to_main\": %.3f, ", ms_between(su.launch, su.main));
  o.appendf("\"process_to_main\": %.3f", ms_between(su.process, su.main));
  for (u32 i = 0; i < su.phases; i++) o.appendf(", \"%s\": %.3f", su.names[i], su.ms[i]);
  o.appendf(", \"process_to_shown\": %.3f", ms_between(su.process, su.shown));
  if (su.launch) o.appendf(", \"launch_to_shown\": %.3f", ms_between(su.launch, su.shown));
  if (su.gpu_ready) o.appendf(", \"main_to_gpu_ready\": %.3f", ms_between(su.main, su.gpu_ready));
  if (su.gpu_frame) {
    o.appendf(", \"process_to_gpu_frame\": %.3f", ms_between(su.process, su.gpu_frame));
    if (su.launch) o.appendf(", \"launch_to_gpu_frame\": %.3f", ms_between(su.launch, su.gpu_frame));
  }
  o.append("},\n  \"gpu_init_ms\": {");
  Slice<const gpu::Timing> steps = app.backend()->init_timings();
  for (u32 i = 0; i < steps.len; i++) {
    if (i) o.append(", ");
    json_str(o, steps[i].name);
    o.appendf(": %.3f", steps[i].ms);
  }
  o.append("},\n");
  const Spike::FrameCost& ff = app.first_frame;
  // The first frame is the CPU rasterizer's: render_cpu rasterizes, swap presents with GDI.
  o.appendf("  \"first_frame_ms\": {\"build\": %.3f, \"upload\": %.3f, \"render_cpu\": %.3f, \"swap\": %.3f},\n",
            ff.build, ff.upload, ff.render_cpu, ff.swap);
  auto mb = [](u64 bytes) { return (f64)bytes / (1 << 20); };
  o.append("  \"startup_mb\": {");
  for (u32 i = 0; i < su.phases; i++)
    o.appendf("%s\"%s\": {\"private\": %.2f, \"private_ws\": %.2f, \"working_set\": %.2f}", i ? ", " : "", su.names[i],
              mb(su.mem[i].private_bytes), mb(su.mem[i].private_working_set), mb(su.mem[i].working_set));
  pf::MemoryUsage end = pf::memory_usage();
  o.appendf("},\n  \"end_mb\": {\"private\": %.2f, \"private_ws\": %.2f, \"working_set\": %.2f, \"peak_working_set\": %.2f},\n",
            mb(end.private_bytes), mb(end.private_working_set), mb(end.working_set), mb(end.peak_working_set));
  json_samples(o, "rects_full", full);
  o.append(",\n");
  json_samples(o, "rects_hover", hover);
  o.append(",\n");
  o.appendf("  \"text_first_frame\": {\"total_ms\": %.3f, \"build_ms\": %.3f, \"glyphs\": %u, \"raster_ms\": %.3f, "
            "\"quads\": %u},\n",
            text_first_ms, text_first_build, text_glyphs, text_raster_ms, text_quads);
  json_samples(o, "text_full", text_full);
  o.append(",\n");
  o.appendf("  \"glyph_raster\": {\"glyphs\": %u, \"us_per_glyph\": %.3f, \"wall_us_per_glyph\": %.3f, "
            "\"atlas_clears\": %u},\n",
            raster_glyphs, raster_ms * 1e3 / max(raster_glyphs, 1u), raster_wall_ms * 1e3 / max(raster_glyphs, 1u),
            raster_clears);
  o.appendf("  \"layout_ns_per_char\": {\"ascii\": %.2f, \"intl\": %.2f}\n}\n", layout_ascii, layout_intl);
  bool ok = file_write(cstr(path), o.str().ptr, o.len());
  app.close();
  if (!ok) log_info("spike: cannot write %s", path);
  return ok ? 0 : 1;
}

}  // namespace spike

int main(int argc, char** argv) {
  using namespace iw;
  using namespace spike;
  Startup su;
  su.main = time_ns();
  su.process = pf::process_start_time_ns();
  const char* bench = nullptr;
  const char* mem_report = nullptr;
  bool gl = false, cpu_only = false, warp = false, app_hud = true;
  gpu::SurfaceOptions so;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--bench") == 0 && i + 1 < argc) bench = argv[++i];
    else if (strcmp(argv[i], "--mem-report") == 0 && i + 1 < argc) mem_report = argv[++i];
    else if (strcmp(argv[i], "--launch-qpc") == 0 && i + 1 < argc) su.launch = ticks_to_ns(strtoull(argv[++i], nullptr, 10));
    else if (strcmp(argv[i], "--gl") == 0) gl = true;
    else if (strcmp(argv[i], "--cpu") == 0) cpu_only = true;
    else if (strcmp(argv[i], "--warp") == 0) warp = true;
    else if (strcmp(argv[i], "--no-hud") == 0) app_hud = false;
    else if (strcmp(argv[i], "--driver-threads") == 0) so.driver_threads = gpu::DriverThreads::On;
    else if (strcmp(argv[i], "--no-driver-threads") == 0) so.driver_threads = gpu::DriverThreads::Off;
    else if (strcmp(argv[i], "--no-render-thread") == 0) so.render_thread = false;
  }

  Spike app;
  app.show_hud = app_hud;
  so.gpu = cpu_only ? gpu::SurfaceGpu::None : gl ? gpu::SurfaceGpu::OpenGL : warp ? gpu::SurfaceGpu::Warp : gpu::SurfaceGpu::Auto;
  so.auto_attach = !bench && !mem_report;  // the benchmark attaches the GPU itself, to time each step
  if (mem_report) {
    perf::mem_checkpoint("start");
    gpu::init_step_hook = [](Str step) { perf::mem_checkpoint(step); };
  }
  so.changed = [a = &app] { a->backend_changed(); };

  u64 t = time_ns();
  auto phase = [&](const char* name, u64 end) {
    su.names[su.phases] = name;
    su.mem[su.phases] = pf::memory_usage();
    if (mem_report) perf::mem_checkpoint(cstr(name));  // a walk takes milliseconds: only for the report
    su.ms[su.phases++] = (f64)(i64)(end - t) * 1e-6;
    t = time_ns();  // the memory query is not charged to the next phase
  };
  if (!pf::init()) IW_PANIC("platform init failed");
  phase("platform_init", time_ns());
  app.win = pf::window_create({.title = "inkwell spike",
                               .width = 1280,
                               .height = 800,
                               .min_width = 320,
                               .min_height = 240,
                               .background = kBackground},
                              &app);
  if (!app.win) IW_PANIC("cannot create the window");
  pf::window_set_chrome(app.win, {.dark = true, .caption = kBackground, .text = kText});  // the title bar in the scene's colors
  // The Direct3D 11 device loads GPU drivers for tens of milliseconds: a worker does that while
  // this thread builds and shows the first frame. It starts after the window exists because both
  // load DLLs under the loader lock: started first thing, it slowed window creation from 9 to 12 ms
  // and the first frame by 6.6 ms, for no earlier GPU frame (A/B medians of 8 runs, Iris Xe).
  app.surface = gpu::surface_create(app.win, so);
  phase("window_create", time_ns());
  if (mem_report && app.surface->threaded) {  // the worker's steps do not overlap the next phases
    gpu::surface_join(app.surface);
    phase("gpu_wait", time_ns());
  }
  String err;
  if (!text::font_load(&app.ui, kUiFont, 0, &err) || !text::font_load(&app.mono, kMonoFont, 0, &err))
    IW_PANIC("font: %s", err.c_str());
  phase("fonts", time_ns());
  text::atlas_init(&app.atlas, kAtlasSize);
  app.resized();
  phase("scene", time_ns());
  pf::ShowTiming show;
  pf::window_show(app.win, &show);  // renders the first frame (CPU) before uncloaking
  su.shown = show.shown;
  phase("show", show.shown);
  if (show.activated) {
    t = show.shown;
    phase("activate", show.activated);
  }

  if (bench || mem_report) {
    if (app.surface->threaded && !mem_report) {
      gpu::surface_join(app.surface);
      phase("gpu_wait", time_ns());
    }
    su.gpu_ready = app.surface->gpu_ready;
    gpu::surface_attach(app.surface);
    phase("gpu_attach", time_ns());
    app.hold();
    app.frame();
    app.backend()->finish();
    app.let_go();
    su.gpu_frame = time_ns();
    phase("gpu_first_frame", su.gpu_frame);
  }

  i32 code = 0;
  if (mem_report) {
    // Idle with the window up (messages pumped), then the report.
    static const u32 kIdleSeconds[] = {1, 3, 6};
    for (u32 s : kIdleSeconds) {
      while (time_ns() - su.main < (u64)s * 1000000000ull && pf::pump() && app.win) perf::sleep_ms(5);
      char name[32];
      snprintf(name, sizeof name, "idle %u s", s);
      perf::mem_checkpoint(cstr(name));
    }
    String o;
    o.append("spike memory report, after startup and 6 s idle\n\n");
    perf::mem_checkpoints_report(&o);
    perf::ProcessMemory* pm = heap_new<perf::ProcessMemory>();
    perf::process_memory(pm, {}, 16);
    perf::process_memory_report(*pm, &o);
    heap_delete(pm);
    HeapUse hu = heap_use();
    o.appendf("Ours: heap %.2f MB in blocks; arenas %.2f MB committed\n", (f64)hu.live / 1048576.0,
              (f64)arena_committed_bytes() / 1048576.0);
    if (app.backend()) {
      gpu::GpuMemory g = app.backend()->memory();
      o.appendf("GPU (%.*s): %.2f MB local, %.2f MB non-local\n", (int)app.backend()->name().len(), app.backend()->name().ptr,
                (f64)g.local / 1048576.0, (f64)g.non_local / 1048576.0);
    }
    if (!file_write(cstr(mem_report), o.str().ptr, o.len())) log_info("spike: cannot write %s", mem_report);
  } else {
    code = bench ? run_bench(app, bench, su) : pf::run();
  }
  app.shutdown();
  return code;
}
// Implementation files last (unity build), so windows.h stays out of the code above.
#include "gfx/raster.cpp"
#include "text/font.cpp"
#include "codec/inflate.cpp"
#include "codec/png.cpp"
#include "codec/jpeg.cpp"
#include "codec/image.cpp"
#include "text/glyph_atlas.cpp"
#include "gpu/gpu.cpp"
#include "gpu/gpu_cpu.cpp"
#include "gpu/render_thread.cpp"
#include "gpu/surface.cpp"
#include "perf/memory.cpp"
#include "base/base.cpp"
#if !IW_OS_MACOS
#include "gpu/gpu_gl.cpp"
#endif
#if IW_OS_WINDOWS
#include "gpu/gl_context_wgl.cpp"
#include "gpu/gpu_d3d11.cpp"
#include "platform/platform_win32.cpp"
#elif IW_OS_LINUX
#include "gpu/gl_context_glx.cpp"
#include "platform/platform_x11.cpp"
#elif IW_OS_MACOS
#include "gpu/gpu_metal.mm"
#include "platform/platform_cocoa.mm"
#endif
