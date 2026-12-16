// Gallery tests (apps/gallery on the library): screenshots, typography, benchmarks, pages, and the
// image registry (ui/images.cpp). One translation unit of the tests executable (tests.cpp).
#include "test_hooks.h"
#include "test.h"
#include <stdio.h>
#include <stdlib.h>

#include "test_ui_perf.cpp"
#include "test_gallery_art.cpp"
#if IW_DEBUG
#include "test_gallery_screenshot.cpp"
#endif
#include "test_gallery_combobox.cpp"
#include "test_gallery_typography.cpp"
#include "test_gallery_charts.cpp"
#include "test_gallery_direction.cpp"
#include "test_gallery_scroll_snap.cpp"
#include "test_gallery_bench.cpp"
#include "test_gallery_payments.cpp"
#include "test_text_centering.cpp"
#include "test_playground.cpp"

#include "ui/images.cpp"
void iw_test_hold_image_queue_set(bool hold) {
  auto& p = iw::ui::images_detail::img_pool();
  iw::MutexLock lock(p.mu);
  iw_test_hold_image_queue = hold;
  if (!hold) iw::cond_wake_all(&p.work);
}
#include "test_ui_calendar_pages.cpp"  // checks image registry ownership (internals) after gallery unmount
