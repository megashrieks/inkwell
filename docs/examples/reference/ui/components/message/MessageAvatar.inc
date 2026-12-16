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
              Bubble({.variant = BubbleVariant::Muted},
                  BubbleContent({}, "Without a footer, the avatar sits flush with the bubble bottom.")))),
      Message({.align = MessageAlign::Start},
          MessageAvatar({}, Avatar({.fallback = AvatarFallback({}, "AL")})),
          MessageContent({},
              Bubble({.variant = BubbleVariant::Muted},
                  BubbleContent({}, "With a footer, the avatar shifts up 32 px to stay beside the bubble.")),
              MessageFooter({}, "Delivered 10:04"))));
}
