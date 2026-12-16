#include "format/markdown.h"

using namespace iw;

bool example(const md::Node& node) {
  return node.kind == md::Kind::Item && node.has(md::kTask) && node.has(md::kChecked);
}
