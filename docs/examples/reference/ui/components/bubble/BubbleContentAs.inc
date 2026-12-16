#include "ui/components/bubble.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  StateHandle<bool> sent = use_state(false);
  Node* reply =
      sent.get()
          ? Bubble({.align = BubbleAlign::End},
                   BubbleContent({}, "I forgot my password"))
          : Bubble({.variant = BubbleVariant::Secondary, .align = BubbleAlign::End},
                   BubbleContentAs(Tag::Button, {}, "I forgot my password")
                       ->on_click([sent] { sent.set(true); }));
  return div("flex w-80 flex-col gap-4",
                Bubble({.variant = BubbleVariant::Muted},
                       BubbleContent({}, "How can I help you today?")),
                reply);
}
