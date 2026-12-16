#include "ui/components/code_block.h"

using namespace iw;
using namespace iw::ui;

Node* example() {
  static constexpr u32 kReturnLine[] = {3};
  static constexpr CodeFile kFiles[] = {
      {.filename = "price.cpp",
       .language = syntax::Lang::Cpp,
       .source = "// The price with 20% tax, in cents.\n"
                 "int with_tax(int cents) {\n"
                 "  return cents * 120 / 100;\n"
                 "}",
       .highlighted = {kReturnLine, 1}},
      {.filename = "price.py",
       .language = syntax::Lang::Python,
       .source = "# The price with 20% tax, in cents.\n"
                 "def with_tax(cents):\n"
                 "    return cents * 120 // 100",
       .highlighted = {kReturnLine, 1}},
  };
  return CodeBlock({.files = {kFiles, 2}, .title = "Tax", .numbers = true});
}
