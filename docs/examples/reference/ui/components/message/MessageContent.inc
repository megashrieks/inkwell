#include "ui/components/bubble.h"
#include "ui/components/message.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return MessageGroup({.classes = "w-full"},
      Message({.align = MessageAlign::Start},
          MessageContent({},
              MessageHeader({}, "Maya"),
              BubbleGroup({},
                  Bubble({.variant = BubbleVariant::Muted},
                      BubbleContent({}, "Uploaded the draft notes.")),
                  Bubble({.variant = BubbleVariant::Muted},
                      BubbleContent({}, "Please check the table headers before noon."))),
              MessageFooter({}, "10:12"))),
      Message({.align = MessageAlign::End},
          MessageContent({},
              Bubble({.variant = BubbleVariant::Default, .align = BubbleAlign::End},
                  BubbleContent({}, "On it right after standup.")),
              MessageFooter({}, "Read 10:13"))));
}
