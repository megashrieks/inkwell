// Standalone Windows diagnostic. The memory pass uses a swap chain, never a staging texture.
#include "ui/runtime.h"
#include "../apps/gallery/button_demo.h"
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
#include "ui/paint.cpp"
#include "ui/events.cpp"
#include "ui/overlay.cpp"
#include "ui/icons.cpp"
#include "ui/anim.cpp"
#include "ui/runtime.cpp"
#include "ui/window.cpp"
#include "ui/a11y.cpp"
#include "ui/images.cpp"
#include "codec/inflate.cpp"
#include "codec/png.cpp"
#include "codec/jpeg.cpp"
#include "codec/image.cpp"
#include "ui/text_edit.cpp"
#include "ui/text_input.cpp"
#include "ui/static_selection.cpp"
#include "gpu/gpu.cpp"
#include "base/base.cpp"

static bool probe_carve;
static bool probe_no_dummy;
static void (*probe_at_steps)();
#include <d3d11_1.h>
static DXGI_FORMAT probe_format = DXGI_FORMAT_R8G8B8A8_UNORM;
static UINT probe_misc;
static bool probe_native;
#include "layer_probe_backend.inc"
#include "platform/platform_win32.cpp"

namespace iw::layer_probe {
using namespace gpu;
constexpr int W = 1920, H = 1230;
constexpr UINT rt = D3D11_BIND_RENDER_TARGET, sr = D3D11_BIND_SHADER_RESOURCE;
enum Stage { NoResource, TextureOnly, Rtv, Srv, Views, Group, Bind, Clear, SecondDraw };
struct Variant {
  const char* name;
  Stage stage;
  UINT flags = rt | sr;
  DXGI_FORMAT format = DXGI_FORMAT_R8G8B8A8_UNORM;
  UINT misc = 0, w = 192, h = 64;
  D3D11_USAGE usage = D3D11_USAGE_DEFAULT;
};
constexpr Variant cases[] = {
    {"none", NoResource}, {"group", Group}, {"native", Group}, {"texture", TextureOnly}, {"no-bind", TextureOnly, 0},
    {"rt-only", TextureOnly, rt}, {"sr-only", TextureOnly, sr},
    {"sr-dynamic", TextureOnly, sr, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 192, 64, D3D11_USAGE_DYNAMIC},
    {"bgra", TextureOnly, rt | sr, DXGI_FORMAT_B8G8R8A8_UNORM},
    {"srgb", TextureOnly, rt | sr, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB},
    {"r8", TextureOnly, rt | sr, DXGI_FORMAT_R8_UNORM},
    {"shared", TextureOnly, rt | sr, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_RESOURCE_MISC_SHARED},
    {"tiny", TextureOnly, rt | sr, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 1, 1},
    {"large", TextureOnly, rt | sr, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 1024, 1024},
    {"rtv", Rtv}, {"srv", Srv}, {"views", Views}, {"bind", Bind}, {"clear", Clear}, {"draw", SecondDraw},
    {"draw-bgra", SecondDraw, rt | sr, DXGI_FORMAT_B8G8R8A8_UNORM},
    {"bgra-group", Group, rt | sr, DXGI_FORMAT_B8G8R8A8_UNORM},
    {"srgb-group", Group, rt | sr, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB},
    {"shared-group", Group, rt | sr, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_RESOURCE_MISC_SHARED},
    {"carve", Group}, {"carve-none", NoResource}, {"early-group", Group}, {"handoff", Group},
    {"no-dummy", Group}, {"no-dummy-none", NoResource}};

void check(HRESULT hr) { if (FAILED(hr)) IW_PANIC("probe HRESULT 0x%08lx", (unsigned long)hr); }

void allocate(D3D11Backend& b, const Variant& v, D3D11Layer& l) {
  l.w = (i32)v.w;
  l.h = (i32)v.h;
  D3D11_TEXTURE2D_DESC td = {};
  td.Width = v.w;
  td.Height = v.h;
  td.MipLevels = td.ArraySize = td.SampleDesc.Count = 1;
  td.Format = v.format;
  td.Usage = v.usage;
  td.CPUAccessFlags = v.usage == D3D11_USAGE_DYNAMIC ? D3D11_CPU_ACCESS_WRITE : 0;
  td.BindFlags = v.flags;
  td.MiscFlags = v.misc;
  auto* dev = b.d->device;
  if (probe_carve) {
    // The original RGBA fallback allocation was sized at device creation, not replaced here.
    l.w = b.d->dummy[1].w;
    l.h = b.d->dummy[1].h;
    l.tex = b.d->dummy[1].tex;
    l.tex->AddRef();
    l.srv = b.d->dummy[1].srv;
    l.srv->AddRef();
  } else {
    check(dev->CreateTexture2D(&td, nullptr, &l.tex));
  }

  if (v.stage != TextureOnly && v.stage != Srv) check(dev->CreateRenderTargetView(l.tex, nullptr, &l.rtv));
  if (!l.srv && v.stage != TextureOnly && v.stage != Rtv) check(dev->CreateShaderResourceView(l.tex, nullptr, &l.srv));
}

static D3D11Backend* backend;
static const Variant* variant;
static D3D11Layer resource;
void first_steps() {
  probe_at_steps = nullptr;
  allocate(*backend, *variant, resource);
  if (variant->stage == Group) backend->layers.adopt_first(resource, time_ns());
}

void simple(DrawList& dl) {
  dl.reset();
  dl.damage.push({0, 0, W, H});
  dl.clear = rgb(0x814238);
  dl.push_layer({24, 28, 196, 84}, 0.5f);
  dl.rounded({24, 28, 196, 84}, rgb(0x472d91), 5);
  dl.rect({40, 35, 183, 75}, rgba(0xcf4d99ad));
  dl.pop_layer();
}

void nested(DrawList& dl) {
  dl.reset();
  dl.damage.push({0, 0, W, H});
  dl.push_layer({0, 0, 40, 20}, 0.5f);
  dl.rect({0, 0, 20, 20}, rgb(0xff0000));
  dl.rect({10, 0, 30, 20}, rgb(0x00ff00));
  dl.push_layer({0, 0, 40, 20}, 0.5f);
  dl.rect({25, 0, 40, 20}, rgb(0x0000ff));
  dl.pop_layer();
  dl.pop_layer();
}

void damage_scene(D3D11Backend& b, DrawList& dl, bool grouped) {
  dl.reset();
  dl.clear = rgb(0xffffff);
  dl.damage.push({0, 0, W, H});
  dl.push_layer({0, 0, 32, 16}, 1.0f);
  dl.rect({0, 0, 32, 16}, rgb(0));
  dl.pop_layer();
  if (!grouped) dl.layers.clear();
  b.render(dl);
  dl.reset();
  dl.clear = rgb(0xffffff);
  dl.damage.push({8, 4, 16, 12});
  dl.push_layer({0, 0, 32, 16}, 0.5f);
  dl.rect({0, 0, 32, 16}, rgb(0));
  dl.pop_layer();
  dl.push_layer({20, 0, 32, 16}, 0.5f);
  dl.rect({20, 0, 32, 16}, rgb(0xff0000));
  dl.pop_layer();
}

int run(const Variant& v, Str action, Str scene, const char* path) {
  bool pixels = action == "pixels", timing = action == "time";
  IW_CHECK(pixels || timing || action == "memory");
  probe_carve = cstr(v.name) == "carve" || cstr(v.name) == "carve-none";
  probe_no_dummy = cstr(v.name) == "no-dummy" || cstr(v.name) == "no-dummy-none";
  probe_native = cstr(v.name) == "native";
  probe_format = v.format;
  probe_misc = v.misc;
  HWND win = nullptr;
  if (!pixels && !timing) {
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    win = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP,
                          0, 0, W, H, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    IW_CHECK(win);
    ShowWindow(win, SW_SHOWNOACTIVATE);
  }
  String err;
  D3D11Device* d = d3d11_create_device({}, &err);
  IW_CHECK(d && !d->software);
  const bool handoff = cstr(v.name) == "handoff";
  if (handoff) gpu::surface_detail::warm_layer(d, {192, 64});
  auto* b = static_cast<D3D11Backend*>(create_d3d11_backend(d, win, &err));
  IW_CHECK(b);
  b->resize({W,H});
  D3D11Layer& l = resource;
  backend = b;
  variant = &v;
  if ((v.stage != Group && v.stage != NoResource) || cstr(v.name) == "early-group" || cstr(v.name) == "carve") {
    if (cstr(v.name) == "early-group") first_steps(); else probe_at_steps = first_steps;
  }
  DrawList dl;
  ui::Runtime ui({.instant_animations = true, .now = [] { return (u64)1'000'000'000; }});
  DrawList* frame = &dl;
  if (scene == "button") {
    ui.resize({1280,820}, 1.5f);
    ui.mount(gallery::ButtonDemo);
    ui.on_paint = [&v](DrawList* list) { IW_CHECK(list->layers.len); if (v.stage != Group) list->layers.clear(); };
    ui.frame(b);
    frame = &ui.dl;
  } else {
    if (scene == "nested") nested(dl);
    else if (scene == "damage") damage_scene(*b, dl, v.stage == Group);
    else { IW_CHECK(scene == "simple"); simple(dl); }
    if (v.stage != Group) dl.layers.clear();
    b->render(dl);
  }
  if (v.stage == Bind || v.stage == Clear || v.stage == SecondDraw) {
    b->bind_target({l.rtv, l.w, l.h, {24,28}, kNoLayer});
    const D3D11_RECT rect = {0, 0, l.w, l.h};
    d->ctx->RSSetScissorRects(1, &rect);
    if (v.stage != Bind) {
      const float zero[4] = {};
      d->ctx1->ClearView(l.rtv, zero, &rect, 1);
    }
    if (v.stage == SecondDraw) d->ctx->DrawInstanced(4, 1, 0, 0);
    d->ctx->OMSetRenderTargets(0, nullptr, nullptr);
  }
  b->finish();
  IW_CHECK(!b->lost);
  printf("adapter=%s layers=%u draws=%u", d->device_name.c_str(), b->st.layers, b->st.draw_calls);
  for (const DrawStep& step : b->plan.steps) {
    if (step.kind != StepLayerBegin) continue;
    RectI r = b->plan.sets[step.set].bounds;
    printf(" %dx%d", r.w(), r.h());
  }
  puts("");
  if (v.stage == Group) IW_CHECK(b->st.layers);
  if (pixels) {
    Array<u8> rgba;
    rgba.resize(W*H*4);
    IW_CHECK(path && b->read_pixels({0,0,W,H}, rgba.data) && file_write(cstr(path), rgba.data, rgba.len));
  } else if (timing) {
    printf("cold %.6f %.6f\n", b->st.cpu_ms, b->st.gpu_ms);
    for (u32 i = 0; i < 80; ++i) {
      b->render(*frame);
      b->finish();
      if (i >= 16) printf("frame %.6f %.6f\n", b->st.cpu_ms, b->st.gpu_ms);
    }
    // Measure throughput as elapsed time through retirement, without a synchronization per frame.
    for (u32 sample = 0; sample < 9; ++sample) {
      u64 start = time_ns();
      for (u32 i = 0; i < 32; ++i) b->render(*frame);
      b->finish();
      if (sample) printf("batch %.6f\n", (f64)(time_ns() - start) / 32e6);
    }
  } else {
    // As with idle trim, give up the texture and views and flush before the four-second sample.
    d3d11_free_layer(l);
    b->trim();
    d->ctx->Flush();
    IW_CHECK(!b->st.layers);
    puts("ready");
    fflush(stdout);
    Sleep(10000);
  }
  d3d11_free_layer(l);
  ui.detach_backend(b);
  heap_delete(b);
  if (win) DestroyWindow(win);
  return 0;
}
}  // namespace iw::layer_probe

int main(int argc, char** argv) {
  using namespace iw::layer_probe;
  if (argc >= 4) for (const Variant& v : cases)
    if (!strcmp(v.name, argv[1])) return run(v, iw::cstr(argv[2]), iw::cstr(argv[3]), argc > 4 ? argv[4] : nullptr);
  fprintf(stderr, "expected VARIANT memory|pixels|time simple|button|nested|damage [rgba path]\n");
  return 1;
}
#include "text/native_shape.cpp"
