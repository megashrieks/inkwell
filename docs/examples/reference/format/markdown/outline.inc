#include "format/markdown.h"

using namespace iw;

void example(Str input, Arena& arena, String* outline) {
  const md::Doc* doc = md::parse(input, arena, {.mentions = false, .ticket_refs = false});
  md::dump(doc, outline, {.ranges = true});
}
