#include "ui/components/avatar.h"
#include "ui/components/button.h"
#include "ui/components/hover_card.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div(
      "flex justify-center pt-1",
      HoverCard({.open_delay = 200, .close_delay = 150},
           HoverCardTrigger({},
                Button({.variant = ButtonVariant::Link}, "@inkwell")),
           HoverCardContent({.classes = "flex w-72 gap-3"},
                Avatar({}, AvatarFallback({}, "IW")),
                div("flex flex-col gap-1",
                       el(Tag::H4, "text-sm font-semibold", "@inkwell"),
                       el(Tag::P, "text-sm text-muted-foreground",
                             "Native desktop UI toolkit and rich text editor."),
                       div("text-xs text-muted-foreground", "Joined December 2021")))));
}

