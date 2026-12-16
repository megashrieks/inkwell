#include "ui/components/kbd.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div(
      "flex flex-col gap-2.5",
      div("flex items-center justify-between gap-4",
             txt("text-sm", "Command palette"),
             KbdGroup({}, Kbd({}, "Ctrl"),
                      el(Tag::Span, "text-xs text-muted-foreground", "+"),
                      Kbd({}, "K"))),
      div("flex items-center justify-between gap-4",
             txt("text-sm", "Toggle bold"),
             KbdGroup({}, Kbd({}, "Ctrl"),
                      el(Tag::Span, "text-xs text-muted-foreground", "+"),
                      Kbd({}, "B"))),
      div("flex items-center justify-between gap-4",
             txt("text-sm", "Find next"),
             KbdGroup({}, Kbd({}, "Shift"), Kbd({}, "F3"))));
}

