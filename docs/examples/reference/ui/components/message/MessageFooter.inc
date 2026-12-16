#include "ui/components/bubble.h"
#include "ui/components/message.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return MessageGroup({.classes = "w-full"},
      Message({.align = MessageAlign::Start},
          MessageContent({},
              Bubble({.variant = BubbleVariant::Muted},
                  BubbleContent({}, "Pushed the updated fixture set.")),
              MessageFooter({}, "Sent 14:20"))),
      Message({.align = MessageAlign::End},
          MessageContent({},
              Bubble({.variant = BubbleVariant::Default, .align = BubbleAlign::End},
                  BubbleContent({}, "Verified locally. Ready to merge.")),
              MessageFooter({}, "Read 14:22"))));
}
