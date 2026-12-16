// Abstraction tax: the gpu::Backend interface (virtual calls) against calling the platform backend's
// own class directly, as an app written against Direct3D 11 alone would (its render() is the
// hand-written D3D11 code: the abstraction is the interface around it).
//   tax_backend_frame   one frame of the list scene (a hover frame, alternating rows) rendered and
//                       finished through gpu::Backend* against the same calls on D3D11Backend
//                       (final: the compiler binds them directly); each side renders to its own
//                       canvas, and both read back the same pixels after a full frame and after
//                       each of a few hover frames
// Windows only (the D3D11 backend); skipped without a D3D11 device.
#include "tax.h"
#include "text/text_layout.h"

using namespace iw;
using namespace iw::bench;

#if IW_OS_WINDOWS
namespace {

// The direct calls, defined after the backend's implementation file (unity build).
void direct_frame(gpu::Backend* gb, const gpu::DrawList& dl);

}  // namespace

BENCH(tax_backend_frame) {
  // Each side renders to a canvas of its own (the abstraction's, the hand side's), so each side's
  // pixels are its own work. A backend owns its device.
  String err;
  auto backend = [&]() -> gpu::Backend* {
    gpu::D3D11Device* dev = gpu::d3d11_create_device({.debug = false}, &err);
    return dev ? gpu::create_d3d11_backend(dev, nullptr, &err) : nullptr;
  };
  gpu::Backend* ga = backend();
  gpu::Backend* gh = ga ? backend() : nullptr;
  if (!gh) {
    heap_delete(ga);
    b.skip("no Direct3D 11 device");
    return;
  }
  Scene* s = heap_new<Scene>(SceneKind::List);
  s->settle();
  V2i vp = {(i32)s->viewport.x, (i32)s->viewport.y};
  gpu::Texture tex[2];
  gpu::Backend* gbs[2] = {ga, gh};
  for (u32 k = 0; k < 2; k++) {
    gbs[k]->set_vsync(false);
    gbs[k]->resize(vp);
    text::atlas_drop_texture(&s->rt.atlas);
    text::atlas_upload(&s->rt.atlas, gbs[k]);
    tex[k] = s->rt.atlas.texture;
  }
  auto with_atlas = [&](gpu::DrawList& dl, gpu::Texture t) {
    for (gpu::Batch& bt : dl.batches)
      if (!bt.gray) bt.gray = t;
  };

  // A full frame, then the two hover frames the timed iterations alternate, for each side's atlas.
  gpu::DrawList full[2], hovers[2][2];
  s->rt.repaint();
  s->frame();
  RecordedFrame rec;
  record_frame(&rec, s->rt.dl);
  for (u32 k = 0; k < 2; k++) {
    emit_direct(full[k], rec);
    full[k].damage.clear();
    full[k].damage.push({0, 0, vp.x, vp.y});
    with_atlas(full[k], tex[k]);
  }
  for (u32 j = 0; j < 2; j++) {
    s->hover();
    record_frame(&rec, s->rt.dl);
    for (u32 k = 0; k < 2; k++) {
      emit_direct(hovers[k][j], rec);
      with_atlas(hovers[k][j], tex[k]);
    }
  }

  u32 ka = 0, kh = 0;
  gpu::Backend* volatile through = ga;  // the app holds the interface, as Runtime does
  auto abs = [&] {
    gpu::Backend* g = through;
    g->render(hovers[0][ka++ & 1]);
    g->finish();
  };
  auto hand = [&] { direct_frame(gh, hovers[1][kh++ & 1]); };
  // Same pixels: the full frame, then each of a few hover frames, each side on its own canvas.
  auto same = [&] {
    usize bytes = (usize)vp.x * (usize)vp.y * 4;
    u8* pa = (u8*)heap_alloc(bytes);
    u8* ph = (u8*)heap_alloc(bytes);
    ga->render(full[0]);
    ga->finish();
    direct_frame(gh, full[1]);
    bool ok = ga->read_pixels({0, 0, vp.x, vp.y}, pa) && gh->read_pixels({0, 0, vp.x, vp.y}, ph) && memcmp(pa, ph, bytes) == 0;
    for (u32 i = 0; i < 4 && ok; i++) {
      abs();
      hand();
      ok = ga->read_pixels({0, 0, vp.x, vp.y}, pa) && gh->read_pixels({0, 0, vp.x, vp.y}, ph) && memcmp(pa, ph, bytes) == 0;
    }
    heap_free(pa);
    heap_free(ph);
    return ok;
  };
  b.pair(abs, hand, same);

  text::atlas_drop_texture(&s->rt.atlas);
  heap_delete(s);
  heap_delete(gh);
  heap_delete(ga);
}
#else
BENCH(tax_backend_frame) { b.skip("Windows only (the Direct3D 11 backend)"); }
#endif

// Implementation files last (unity build).
#include "unity_ui.inc"
#include "unity_gpu.inc"

#if IW_OS_WINDOWS
namespace {

void direct_frame(gpu::Backend* gb, const gpu::DrawList& dl) {
  gpu::D3D11Backend* d = static_cast<gpu::D3D11Backend*>(gb);
  d->render(dl);
  d->finish();
}

}  // namespace
#endif