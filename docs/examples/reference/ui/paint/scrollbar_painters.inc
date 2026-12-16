#include "ui/paint.h"

using namespace iw;
using namespace iw::ui;

void example(Document* doc, Element* list) {
  scrollbar_painters(doc, list, {.thumb = [](const ScrollbarPartPaint& p) {
    p.dl->rounded(p.rect, p.state == ScrollbarActive ? rgb(0x3E63DD) : p.color, p.radius);
  }});
}
