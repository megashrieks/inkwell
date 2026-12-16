#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

Node* example() {
  static constexpr Str kTags[] = {"Layout", "Paint", "Text", "Input"};
  return VirtualList({.count = 1000,
           .row =
               [](u32 i) {
                 return div(
                     "flex h-8 items-center justify-between border-b border-border/60 px-3 text-sm text-foreground",
                     txt("font-medium", fmt("Entry #%04u", i + 1)),
                     txt("text-xs text-muted-foreground", kTags[i % 4]));
               },
           .row_height = 32,
           .classes = "h-[162px] w-72 rounded-md border border-border bg-card"});
}
