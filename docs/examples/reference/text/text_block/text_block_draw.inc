#include "text/text_block.h"

using namespace iw;
using namespace iw::text;

auto example(TextBlock* b, gpu::DrawList* dl, GlyphAtlas* atlas, gpu::Texture texture, const TextDraw& d) {
  return text_block_draw(b, dl, atlas, texture, d);
}
