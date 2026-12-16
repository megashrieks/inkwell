#include "ui/paint.h"

using namespace iw;
using namespace iw::ui;

void example(Document* doc, Element* list) {
  ScrollbarMarker errors[] = {{.offset = 1200, .length = 18, .color = rgb(0xE5484D)}};
  scrollbar_markers(doc, list, 1, {errors, IW_COUNT(errors)}, ScrollbarMarkerPress::Jump);
}
