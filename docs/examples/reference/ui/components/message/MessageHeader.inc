#include "ui/components/bubble.h"
#include "ui/components/message.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return MessageGroup({.classes = "w-full"},
      Message({.align = MessageAlign::Start},
          MessageContent({},
              MessageHeader({.classes = "gap-1.5"}, el(Tag::Span, "", "Maya"), el(Tag::Span, "text-muted-foreground/70", "11:02")),
              Bubble({.variant = BubbleVariant::Muted},
                  BubbleContent({}, "Filled bubbles keep 12 px horizontal padding on the header.")))),
      Message({.align = MessageAlign::Start},
          MessageContent({},
              MessageHeader({.classes = "gap-1.5"}, el(Tag::Span, "", "Assistant"), el(Tag::Span, "text-muted-foreground/70", "11:03")),
              Bubble({.variant = BubbleVariant::Ghost},
                  BubbleContent({}, "Ghost bubbles drop header padding to 0 so sender text aligns flush.")))));
}
