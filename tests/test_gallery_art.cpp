#include "test.h"
#include "codec/image.h"
#include "../apps/gallery/art/scene_jpeg.h"
#include "../apps/gallery/gallery_app.h"
#include "ui/testing.h"

TEST(gallery_art_matches_original_streams_and_pixels) {
  using namespace iw;
  using namespace gallery::art;
  // Recorded from the original embedded JPEGs and their full-resolution RGBA decodes.
  auto check = [](Scene scene, u32 length, u32 stream_crc, u32 pixel_crc) {
    auto encoded = scene_jpeg(scene);
    REQUIRE_EQ(encoded.len, length);
    EXPECT_EQ(codec::crc32(0, encoded.data, encoded.len), stream_crc);
    codec::Image decoded;
    REQUIRE_EQ(codec::image_decode(encoded.slice(), 0, &decoded), codec::ImageError::None);
    EXPECT_EQ(codec::crc32(0, decoded.rgba.data, decoded.rgba.len), pixel_crc);
  };
  check(Scene::Coast, 176961, 0x0a957cf1u, 0xc5ca2c0eu);
  check(Scene::Headland, 193375, 0x2f2c4e2bu, 0xf88041b6u);
}

namespace gallery::test_art {
thread_local Fn<void(const art::SceneCancel&)> on_block_row;
void block_row(const art::SceneCancel& cancel) {
  if (on_block_row) on_block_row(cancel);
}

struct Gate {
  Mutex mutex;
  CondVar cv;
  bool open = false;
  void wait() {
    MutexLock lock(mutex);
    while (!open) cond_wait(&cv, &mutex);
  }
  void release() {
    MutexLock lock(mutex);
    open = true;
    cond_wake_one(&cv);
  }
};

ISOLATED_TEST(gallery_art_worker_refusal_draws_only_the_requested_stream_on_the_caller) {
  art::Artwork pictures;
  u32 rows = 0;
  on_block_row = [&rows](const art::SceneCancel&) { ++rows; };
  iw_test_refuse_thread = true;
  pictures.start();
  iw_test_refuse_thread = false;
  Router router(routes::kTable);
  testing::Screen screen({.viewport = {1280, 820}, .pixels = true});
  screen.mount(Gallery, GalleryProps{.router = &router, .artwork = &pictures, .stats = false});
  EXPECT_EQ(rows, 0u);
  router.navigate("/images");
  screen.act();
  EXPECT(screen.query_by_text("loaded"));
  u32 coast_rows = rows;
  EXPECT(coast_rows > 0);
  auto coast = pictures.view(art::Scene::Coast);
  EXPECT_EQ(codec::crc32(0, coast.data, coast.len), 0x0a957cf1u);
  EXPECT_EQ(rows, coast_rows);
  auto portrait = pictures.view(art::Scene::Headland);
  EXPECT_EQ(codec::crc32(0, portrait.data, portrait.len), 0x2f2c4e2bu);
  EXPECT(rows > coast_rows);
  on_block_row = nullptr;
}

ISOLATED_TEST(gallery_art_destruction_cancels_a_parked_block_row_without_publishing) {
  struct Probe {
    Gate entered;
    u32 rows = 0, deliveries = 0;
    bool saw_cancel = false;
  } p;
  u64 closing;
  {
    art::Artwork pictures([&p] {
      on_block_row = [&p](const art::SceneCancel& cancel) {
        if (++p.rows != 1) return;
        p.entered.release();
        // The destructor opens this gate by requesting cancellation, not by finishing the image.
        u64 parked = time_ns();
        while (!cancel.requested() && ms_since(parked) < 5000) {}
        p.saw_cancel = cancel.requested();
      };
    }, [&p](Fn<void()>) { ++p.deliveries; });
    pictures.start();
    p.entered.wait();
    pictures.watch(art::Scene::Coast, {});
    pictures.watch(art::Scene::Headland, {});
    closing = time_ns();
  }
  EXPECT(ms_since(closing) < 5000);
  EXPECT(p.saw_cancel);
  EXPECT_EQ(p.rows, 1u);
  EXPECT_EQ(p.deliveries, 0u);
}

ISOLATED_TEST(gallery_art_route_before_ready_then_delivered_after_other_window_closes) {
  Gate gate;
  Array<Fn<void()>> posted;
  art::Artwork pictures([&gate] { gate.wait(); }, [&posted](Fn<void()> task) { posted.push(task); });
  pictures.start();
  Router router(routes::kTable);
  testing::Screen screen({.viewport = {1280, 820}, .pixels = true});
  screen.mount(Gallery, GalleryProps{.router = &router, .artwork = &pictures, .stats = false});
  router.navigate("/images");
  screen.act();
  EXPECT(screen.query_by_text("loading"));
  EXPECT(!screen.rt.pending());
  EXPECT_EQ(image_stats(&screen.doc).probes, 0u);
  {
    Router other(routes::kTable, {.initial = "/aspect-ratio"});
    testing::Screen closed;
    closed.mount(Gallery, GalleryProps{.router = &other, .artwork = &pictures, .stats = false});
    gate.release();
    pictures.join();
  }
  EXPECT_EQ(posted.len, 3u);
  for (auto& task : posted) task();
  screen.act();
  EXPECT(screen.query_by_text("loaded"));
  EXPECT(image_stats(&screen.doc).uploads > 0);
  EXPECT_EQ(image_stats(&screen.doc).errors, 0u);
}

ISOLATED_TEST(gallery_art_exit_during_generation) {
  Gate gate;
  u32 deliveries = 0;
  {
    art::Artwork pictures([&gate] { gate.wait(); }, [&deliveries](Fn<void()>) { ++deliveries; });
    pictures.start();
    {
      Router router(routes::kTable, {.initial = "/aspect-ratio"});
      testing::Screen closed;
      closed.mount(Gallery, GalleryProps{.router = &router, .artwork = &pictures, .stats = false});
      EXPECT_EQ(image_stats(&closed.doc).probes, 0u);
    }
    // The UI is already gone. Let the producer run while its owner is being destroyed.
    gate.release();
  }
  EXPECT_EQ(deliveries, 0u);
}
}  // namespace gallery::test_art
