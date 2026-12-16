// Text input in a real window (Windows): the gallery in an AppWindow at 1.5x, its inputs clicked
// through WM_LBUTTONDOWN and WM_LBUTTONUP at device pixels and typed into through WM_CHAR, the way a
// user's clicks and keys arrive. Included after platform_win32.cpp (same translation unit: the test
// forces the window's scale and reads its input method state).
#include "test.h"
#include "../apps/gallery/gallery_app.h"
#include "ui/app_window.h"

namespace iw::test_text_input_win32 {

using namespace iw::platform;
using ui::Element;

Element* find_id(Element* el, Str id) {
  if (const ui::Attr* a = ui::find_attr(el, "id"); a && a->value == id) return el;
  for (Element* c = el->first; c; c = c->next)
    if (Element* f = find_id(c, id)) return f;
  return nullptr;
}

// The frames the window asks for, as the message loop runs them.
void frames(ui::AppWindow& app) {
  for (u32 i = 0; i < 100 && app.rt.pending(); i++) app.on_frame(app.window);
}

// A logical point as a client point in device px (mouse message coordinates).
LPARAM client_lp(Window* w, V2 p) { return MAKELPARAM((WORD)lroundf(p.x * w->scale), (WORD)lroundf(p.y * w->scale)); }

void wheel(ui::AppWindow& app, V2 p, i32 notches) {
  POINT pt = {(LONG)lroundf(p.x * app.window->scale), (LONG)lroundf(p.y * app.window->scale)};
  ClientToScreen(app.window->hwnd, &pt);  // wheel messages carry screen coordinates
  SendMessageW(app.window->hwnd, WM_MOUSEWHEEL, MAKEWPARAM(0, (WORD)(i16)(notches * WHEEL_DELTA)), MAKELPARAM(pt.x, pt.y));
  frames(app);
}

bool has_ring(const Element* el) {
  const ui::Style* st = ui::computed_style(el);
  const ui::ShadowList* l = st->shadows;
  for (u32 i = 0; l && i < l->count; i++)
    if (l->layers[i].source == ui::ShadowFromRing && l->layers[i].spread > 0) return true;
  return st->layout.border[0] > 0 && st->border_color[0].a > 0;
}

TEST(text_input_win32_window_click_focuses_types_and_blinks_at_1_5x) {
  if (!iw::test_platform::platform_ready()) return;
  u64 clock = 1000000000;
  ui::Router router(gallery::routes::kTable, {.initial = "/card"});
  ui::AppWindow app(ui::RuntimeOptions{.now = [&clock] { return clock; }});
  REQUIRE(app.open({.title = "inkwell text input test", .width = 1280, .height = 820}, {.gpu = gpu::SurfaceGpu::None}));
  Window* w = app.window;
  HWND h = w->hwnd;
  w->shown = true;  // never on screen, but emits events as if it were
  w->scale = 1.5f;  // a display at 150%
  app.on_event(w, {.kind = EventKind::Scale});
  app.rt.mount(gallery::Gallery, gallery::GalleryProps{.app = &app, .router = &router, .stats = false});
  app.rt.theme.set_root_classes(gallery::kRootLight);
  frames(app);
  ui::Document& doc = app.rt.doc;
  EXPECT_EQ(doc.scale, 1.5f);
  const char* const ids[] = {"email", "input-required", "gallery-email"};
  for (const char* id : ids) {
    bool below_fold = cstr(id) == "input-required";
    if (below_fold || cstr(id) == "gallery-email") {
      router.navigate(below_fold ? Str("/input") : Str("/form"));
      frames(app);
    }
    Element* input = find_id(doc.root, cstr(id));
    REQUIRE(input);
    Element* page = input->parent;
    while (page && page->tag != ui::Tag::Main) page = page->parent;
    REQUIRE(page);
    f32 scroll_before = page->scroll().y;
    if (below_fold) REQUIRE(ui::element_box(input, &doc).border.y0 >= doc.viewport.y);
    V2 mid = {doc.viewport.x * 0.5f, doc.viewport.y * 0.5f};
    for (u32 i = 0; i < 60 && ui::element_box(input, &doc).border.y1 > doc.viewport.y - 20; i++) wheel(app, mid, -1);
    for (u32 i = 0; i < 60 && ui::element_box(input, &doc).border.y0 < 60; i++) wheel(app, mid, 1);
    Rect b = ui::element_box(input, &doc).border;
    REQUIRE(b.y0 >= 0 && b.y1 <= doc.viewport.y);
    if (below_fold) REQUIRE(page->scroll().y > scroll_before);
    V2 c = {(b.x0 + b.x1) * 0.5f, (b.y0 + b.y1) * 0.5f};
    SendMessageW(h, WM_MOUSEMOVE, 0, client_lp(w, c));
    EXPECTF(app.cursor == Cursor::IBeam, "%s: cursor %d over the input", id, (int)app.cursor);
    SendMessageW(h, WM_LBUTTONDOWN, MK_LBUTTON, client_lp(w, c));
    SendMessageW(h, WM_LBUTTONUP, 0, client_lp(w, c));
    frames(app);
    EXPECTF(doc.focus == input, "%s: not focused by the click", id);
    EXPECTF((input->state & ui::StateFocusVisible) && has_ring(input), "%s: no focus ring", id);
    EXPECTF(ui::text_field_caret_visible(&app.rt.text_input, input), "%s: no caret", id);
    // The input method is on, its candidate window at the caret (in the input).
    EXPECTF(w->ime_enabled && w->ime_rect_set, "%s: input methods %d %d", id, (int)w->ime_enabled, (int)w->ime_rect_set);
    EXPECTF(w->ime_rect.x0 >= b.x0 && w->ime_rect.x1 <= b.x1 && w->ime_rect.y0 >= b.y0 && w->ime_rect.y1 <= b.y1,
            "%s: candidate rect %g %g %g %g outside the input", id, w->ime_rect.x0, w->ime_rect.y0, w->ime_rect.x1,
            w->ime_rect.y1);
    SendMessageW(h, WM_CHAR, 'h', 1);
    SendMessageW(h, WM_CHAR, 'i', 1);
    frames(app);
    EXPECTF(input->text == Str("hi"), "%s: typed '%.*s'", id, (int)input->text.len(), input->text.ptr);
    // The caret blinks on the runtime's clock: off, then on again.
    clock += 600000000;
    frames(app);
    EXPECTF(!ui::text_field_caret_visible(&app.rt.text_input, input), "%s: the caret did not blink off", id);
    clock += 600000000;
    frames(app);
    EXPECTF(ui::text_field_caret_visible(&app.rt.text_input, input), "%s: the caret did not blink on", id);
  }
  // Clicking outside any text control blurs it: input methods turn off.
  SendMessageW(h, WM_LBUTTONDOWN, MK_LBUTTON, client_lp(w, {4, 4}));
  SendMessageW(h, WM_LBUTTONUP, 0, client_lp(w, {4, 4}));
  frames(app);
  EXPECT(!w->ime_enabled);
  app.close();
  sweep_dead_windows();
}

// AppWindow::set_scale_override (the playground's DPI switch): the UI renders at another scale than
// the window's. The viewport is the window's pixels over it, and pointer positions and the input
// method's caret rect convert between the window's logical px and the UI's.
TEST(text_input_win32_scale_override_converts_pointer_and_caret) {
  if (!iw::test_platform::platform_ready()) return;
  ui::Router router(gallery::routes::kTable, {.initial = "/card"});  // outlives the window's runtime (declared first)
  ui::AppWindow app;
  REQUIRE(app.open({.title = "inkwell scale override test", .width = 1280, .height = 820}, {.gpu = gpu::SurfaceGpu::None}));
  Window* w = app.window;
  HWND h = w->hwnd;
  w->shown = true;
  w->scale = 1.0f;
  app.on_event(w, {.kind = EventKind::Scale});
  app.rt.mount(gallery::Gallery, gallery::GalleryProps{.app = &app, .router = &router, .stats = false});
  app.rt.theme.set_root_classes(gallery::kRootLight);
  frames(app);
  ui::Document& doc = app.rt.doc;
  V2i px = window_size_px(w);
  app.set_scale_override(2);
  frames(app);
  EXPECT_EQ(doc.scale, 2.0f);
  EXPECT_EQ(doc.viewport.x, (f32)px.x / 2);
  EXPECT_EQ(doc.viewport.y, (f32)px.y / 2);
  Element* input = find_id(doc.root, "email");
  REQUIRE(input);
  ui::scroll_into_view(input);
  frames(app);
  Rect b = ui::element_box(input, &doc).border;  // UI logical px
  REQUIRE(b.y0 >= 0 && b.y1 <= doc.viewport.y);
  V2 c = {(b.x0 + b.x1) * 0.5f, (b.y0 + b.y1) * 0.5f};
  V2 at = {c.x * 2, c.y * 2};  // the window's logical px (its scale is 1)
  SendMessageW(h, WM_LBUTTONDOWN, MK_LBUTTON, client_lp(w, at));
  SendMessageW(h, WM_LBUTTONUP, 0, client_lp(w, at));
  frames(app);
  EXPECT(doc.focus == input);
  // The candidate window goes to the caret in the window's logical px: inside the input, doubled.
  EXPECT(w->ime_rect_set);
  EXPECTF(w->ime_rect.x0 >= b.x0 * 2 && w->ime_rect.x1 <= b.x1 * 2 && w->ime_rect.y0 >= b.y0 * 2 && w->ime_rect.y1 <= b.y1 * 2,
          "candidate rect %g %g %g %g outside the input", w->ime_rect.x0, w->ime_rect.y0, w->ime_rect.x1, w->ime_rect.y1);
  // Back to the window's scale.
  app.set_scale_override(0);
  frames(app);
  EXPECT_EQ(doc.scale, 1.0f);
  EXPECT_EQ(doc.viewport.x, (f32)px.x);
  app.close();
  sweep_dead_windows();
}

// A private native record, no HWND, message loop, system clipboard or live input method.
TEST(playground_native_dpi_republishes_stationary_caret) {
  Window w;
  w.shown = true;  // read only the record's cached frame
  w.size_px = {320, 160};
  gpu::Surface surface;
  surface.size = w.size_px;
  ui::AppWindow app;
  bool was_dirty = g.ime_dirty;
  app.window = &w;
  app.surface = &surface;
  app.rt.on_chrome = nullptr;
  app.set_scale_override(2);
  app.rt.mount(+[]() { return ui::el(ui::Tag::Input, "m-2 w-24 h-8")->attr("id", "field"); });
  app.rt.frame(nullptr);
  ui::focus(&app.rt.doc, find_id(app.rt.doc.root, "field"), true);
  app.rt.frame(nullptr);
  Rect before = w.ime_rect;
  Rect logical = app.rt.text_input.ime_rect;
  w.scale = 2;  // unchanged viewport, UI scale and logical caret; only native conversion changed
  app.on_event(&w, {.kind = EventKind::Scale});
  app.rt.frame(nullptr);
  EXPECT(w.ime_rect_set && !before.empty());
  EXPECT_EQ(app.rt.doc.scale, 2.0f);
  EXPECT_EQ(app.rt.text_input.ime_rect, logical);
  EXPECT_EQ(w.ime_rect, logical);
  EXPECT_EQ(before, (Rect{logical.x0 * 2, logical.y0 * 2, logical.x1 * 2, logical.y1 * 2}));
  app.window = nullptr;
  app.surface = nullptr;
  g.ime_dirty = was_dirty;
}

}  // namespace iw::test_text_input_win32
