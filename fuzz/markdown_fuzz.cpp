// libFuzzer target: Markdown is untrusted input (pasted text, files, messages from collaborators).
// The first byte picks the options (bit 0: GFM, bit 1: mentions, bit 2: ticket refs, bits 3-7: the
// nesting cap), the rest is the Markdown text. Every input must give a tree whose node ranges stay
// in the input, inside their parent and in order among siblings, and the renderers must terminate.
#include "base/base.h"
#include "format/markdown.h"

using namespace iw;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size == 0 || size > 65536) return 0;
  md::Options opt;
  opt.gfm = data[0] & 1;
  opt.mentions = (data[0] & 2) != 0;
  opt.ticket_refs = (data[0] & 4) != 0;
  opt.max_nesting = (data[0] >> 3) + 1;
  Str src((const char*)data + 1, size - 1);
  Arena& a = scratch();
  ArenaScope scope(a);
  md::Doc* doc = md::parse(src, a, opt);
  IW_CHECK(doc && doc->root && doc->root->kind == md::Kind::Document);
  u32 count = 0;
  for (md::Walk w{doc->root}; w.next();) {
    if (!w.entering) continue;
    const md::Node* x = w.node;
    count++;
    IW_CHECK(x->start <= x->end && x->end <= src.len());
    if (x->parent) IW_CHECK(x->parent->start <= x->start && x->end <= x->parent->end);
    if (x->next) IW_CHECK(x->end <= x->next->start && x->next->prev == x && x->next->parent == x->parent);
  }
  IW_CHECK(count == doc->nodes);
  String out;
  // Short table rows pad to the header's width, so the HTML can be far larger than the input.
  if (md::to_html(doc, &out, {.max_bytes = 1u << 24})) IW_CHECK(out.len() <= (1u << 24));
  else IW_CHECK(out.len() == 0);
  out.clear();
  md::dump(doc, &out, {.ranges = true});
  return 0;
}

#include "format/markdown.cpp"
#include "base/base.cpp"
