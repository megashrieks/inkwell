#include "ui/components/avatar.h"
#include "ui/components/bubble.h"
#include "ui/components/message.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return MessageGroup({.classes = "w-full"},
      Message({.align = MessageAlign::Start},
          MessageAvatar({}, Avatar({.fallback = AvatarFallback({}, "MR")})),
          MessageContent({},
              MessageHeader({.classes = "gap-1.5"}, el(Tag::Span, "", "Maya"), el(Tag::Span, "text-muted-foreground/70", "09:41")),
              Bubble({.variant = BubbleVariant::Muted},
                  BubbleContent({}, "Shipped the layout fix to staging.")))),
      Message({.align = MessageAlign::End},
          MessageAvatar({}, Avatar({.fallback = AvatarFallback({}, "YO")})),
          MessageContent({},
              Bubble({.variant = BubbleVariant::Default, .align = BubbleAlign::End},
                  BubbleContent({}, "Looks crisp. Merging now.")),
              MessageFooter({}, "Read 09:42"))));
}
