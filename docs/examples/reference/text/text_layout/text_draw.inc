#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const TextLayout* t, gpu::DrawList* dl, GlyphAtlas* atlas, gpu::Texture texture, const TextDraw& d) {
  return text_draw(t, dl, atlas, texture, d);
}
