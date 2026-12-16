#include "ui/components/code_block.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  static constexpr CodeFile kFiles[] = {
      {.filename = "hello.py", .language = syntax::Lang::Python, .source = "print(\"Hello\")"}};
  const CodeBlockProps a{.files = {kFiles, 1}, .title = "Greeting"};
  const CodeBlockProps b{.files = {kFiles, 1}, .title = "Greeting"};
  return a == b;
}
