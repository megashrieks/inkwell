#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

// A carousel of four 300 px pages that wheel, keys, drags, pans and flings come to rest on.
auto example(Document* doc, Element* carousel) {
  static const f32 pages[] = {0, 300, 600, 900};
  scroll_snap(doc, carousel, {.x = {pages, IW_COUNT(pages)}});
}
