#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

f32 example(const TextLayout* layout, const TextLine& line, u32 run) {
  return text_visual_run(layout, line, run).width;
}
