#pragma once
#include "section.h"

namespace gallery {

inline Node* MessageScrollerDemo() {
  auto count = use_state<u32>(40);
  auto list = use_virtual_list();
  return div("flex w-full max-w-md flex-col gap-3",
      MessageScroller({.count = count.get(), .row = [](u32 i) {
        return Message({.align = i % 2 ? MessageAlign::End : MessageAlign::Start, .classes = "p-2"},
            MessageContent({}, MessageHeader({}, fmt("Message %u", i + 1)),
                Bubble({}, BubbleContent({}, i % 2 ? Str("Yes, I have the notes.") : Str("Ready to start?")))));
      }, .classes = "h-64 rounded-md border", .handle = list, .aria_label = "Conversation"}),
      div("flex items-center gap-2",
          Button({.size = ButtonSize::Sm, .on_click = [count] { count.set(count.get() + 1); }}, "Append message"),
          Button({.size = ButtonSize::Sm, .on_click = [list] { list.scroll_to_index(12, ScrollAlign::Start); }},
                 "Read older"),
          Button({.size = ButtonSize::Sm, .on_click = [list] { list.scroll_to_index(list.count() - 1, ScrollAlign::End); }},
                 "Latest")),
      txt("text-sm text-muted-foreground", fmt("%u messages", count.get())));
}

inline Node* MessageScrollerPage() {
  return page(section("Message Scroller", "New messages follow the bottom. Scroll up to keep your place.",
                          component(MessageScrollerDemo)));
}

}  // namespace gallery
