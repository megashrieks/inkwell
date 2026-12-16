#include "format/markdown.h"

using namespace iw;

bool example(Arena& arena, String* output) {
  const md::Doc* doc = md::parse("## Reading list", arena);
  return md::to_html(doc, output, {.max_bytes = 4096});
}
