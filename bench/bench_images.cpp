// Decode timings are per source megapixel, including scaled decodes. The grid times a warm
// wheel frame including texture sampling on the portable CPU backend.
#include "harness.h"
#include "ui/images.h"
#include "ui/testing.h"
#include "../apps/gallery/art/scene_jpeg.h"

using namespace iw;
using namespace iw::bench;
using namespace iw::ui;
using namespace iw::ui::testing;

namespace {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
#pragma clang diagnostic ignored "-Wc++11-narrowing"
constexpr u8 baseline[] = {
#embed "../tests/data/images/opt420.jpg"
};
constexpr u8 progressive[] = {
#embed "../tests/data/images/prog_big.jpg"
};
#pragma clang diagnostic pop

void bench_decode(Bench& b, Slice<const u8> bytes, u32 level) {
  codec::ImageInfo info;
  IW_CHECK(codec::image_probe(bytes, &info) == codec::ImageError::None);
  codec::Image result;
  b.run([&] { IW_CHECK(codec::image_decode(bytes, level, &result) == codec::ImageError::None); });
  b.metric("ms_per_source_megapixel", b.stats.median / (info.w * info.h));
  b.metric("decoded_bytes", result.rgba.len);
}

Node* BenchImageGrid() {
  return div("h-96 overflow-auto", div("grid grid-cols-8", repeat(200, [&](u32 i) {
    return img("size-16 object-cover", fmt("bench:image:%u", i))->key(i);
  })))->test_id("grid");
}
}  // namespace

BENCH(images_baseline_full) { bench_decode(b, {baseline, sizeof baseline}, 0); }
BENCH(images_baseline_half) { bench_decode(b, {baseline, sizeof baseline}, 1); }
BENCH(images_baseline_quarter) { bench_decode(b, {baseline, sizeof baseline}, 2); }
BENCH(images_baseline_eighth) { bench_decode(b, {baseline, sizeof baseline}, 3); }
BENCH(images_progressive_full) { bench_decode(b, {progressive, sizeof progressive}, 0); }
BENCH(images_progressive_half) { bench_decode(b, {progressive, sizeof progressive}, 1); }
BENCH(images_progressive_quarter) { bench_decode(b, {progressive, sizeof progressive}, 2); }
BENCH(images_progressive_eighth) { bench_decode(b, {progressive, sizeof progressive}, 3); }
BENCH(images_gallery_coast_full) { bench_decode(b, gallery::art::scene_jpeg(gallery::art::Scene::Coast).slice(), 0); }
BENCH(images_gallery_coast_half) { bench_decode(b, gallery::art::scene_jpeg(gallery::art::Scene::Coast).slice(), 1); }
BENCH(images_gallery_headland_full) { bench_decode(b, gallery::art::scene_jpeg(gallery::art::Scene::Headland).slice(), 0); }
BENCH(images_gallery_headland_half) { bench_decode(b, gallery::art::scene_jpeg(gallery::art::Scene::Headland).slice(), 1); }

BENCH(images_gallery_generate_pair) {
  using namespace gallery::art;
  Array<u8> coast, headland;
  b.run(steps([&] { coast.release(); headland.release(); }, [&] {
    coast = scene_jpeg(Scene::Coast);
    headland = scene_jpeg(Scene::Headland);
  }, [&] {
    b.require_work(codec::crc32(0, coast.data, coast.len) == 0x0a957cf1u &&
                   codec::crc32(0, headland.data, headland.len) == 0x2f2c4e2bu,
                   "expected both original JPEG streams");
  }));
}

BENCH(images_scroll_grid_200) {
  String names[200];
  for (u32 i = 0; i < 200; i++) {
    names[i].appendf("bench:image:%u", i);
    image_register(names[i].str(), {progressive, sizeof progressive});
  }
  {
    Screen s(ScreenOptions{.viewport = {512, 384}, .pixels = true});
    s.mount(BenchImageGrid);
    auto scroll = [&](f32 direction) {
      s.rt.input({.kind = platform::EventKind::Wheel, .pos = {200, 180}, .wheel = {0, direction}, .time = s.clock});
      s.act();
    };
    for (u32 i = 0; i < 40; i++) scroll(-1);
    for (u32 i = 0; i < 40; i++) scroll(1);
    ImageStats start = image_stats(&s.doc);
    IW_CHECK(start.resident == 200 && start.uploads == 200);
    Element* grid = s.get_by_test_id("grid");
    bool down = false;
    f32 before;
    b.run(iw::bench::steps([&] { before = grid->scroll().y; }, [&] {
      scroll((down = !down) ? -1.f : 1.f);
    }, [&] {
      b.require_work(down ? grid->scroll().y > before : grid->scroll().y < before, "wheel input should move the image grid");
      b.count("frame_allocs", s.rt.stats.allocs);
    }));
    IW_CHECK(image_stats(&s.doc).decodes == start.decodes);
    b.metric("resident_images", start.resident);
    b.metric("decoded_bytes", start.bytes);
  }
  for (const String& name : names) image_unregister(name.str());
}

#include "ui/testing.cpp"
#include "unity_ui.inc"
