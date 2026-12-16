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
              MessageHeader({}, "Maya"),
              Bubble({.variant = BubbleVariant::Muted},
                  BubbleContent({}, "Build green across all targets.")))),
      Message({.align = MessageAlign::Start},
          MessageAvatar({}, Avatar({.fallback = AvatarFallback({}, "AL")})),
          MessageContent({},
              MessageHeader({}, "Alex"),
              Bubble({.variant = BubbleVariant::Muted},
                  BubbleContent({}, "Ready to tag the release.")))),
      Message({.align = MessageAlign::End},
          MessageContent({},
              Bubble({.variant = BubbleVariant::Default, .align = BubbleAlign::End},
                  BubbleContent({}, "Tagging v1.4 now.")))));
}
