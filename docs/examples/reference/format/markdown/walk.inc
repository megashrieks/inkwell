#include "format/markdown.h"

using namespace iw;

void example(const md::Doc& doc) {
  for (md::Walk walk{doc.root}; walk.next();) {
    if (!walk.entering) continue;
    const md::Node* node = walk.node;
    if (node->kind == md::Kind::CodeBlock) {
      Str lang = md::code_language(node);
      log_info("%s: %.*s", md::kind_name(node->kind), (int)lang.len(), lang.ptr);
    }
    if (node->kind == md::Kind::TableCell && node->level == (u8)md::Align::Right) log_info("Right-aligned cell");
  }
}
