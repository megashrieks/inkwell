#include "ui/components/bubble.h"
#include "ui/components/message.h"
#include "ui/components/message_scroller.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  struct Entry {
    u64 id;
    MessageAlign align;
    Str author;
    Str body;
  };
  static constexpr Entry kLog[] = {
      {101, MessageAlign::Start, "Maya", "Kicking off the release verification run."},
      {102, MessageAlign::End, "You", "Running the snapshot suite locally too."},
      {103, MessageAlign::Start, "Alex", "All build and test checks are green."},
      {104, MessageAlign::Start, "Maya", "Changelog updated with the migration notes."},
      {105, MessageAlign::End, "You", "Snapshots matched with zero diffs."},
      {106, MessageAlign::Start, "Alex", "Great, cutting the release tag now."},
  };
  return MessageScroller({
      .count = IW_COUNT(kLog),
      .row = [](u32 i) {
        const Entry& e = kLog[i];
        bool end = e.align == MessageAlign::End;
        return Message({.align = e.align, .classes = "pb-3"},
            MessageContent({},
                end ? nullptr : MessageHeader({}, e.author),
                Bubble({.variant = end ? BubbleVariant::Default : BubbleVariant::Muted,
                        .align = end ? BubbleAlign::End : BubbleAlign::Start},
                    BubbleContent({}, e.body))));
      },
      .key = [](u32 i) { return kLog[i].id; },
      .classes = "h-64 rounded-lg border p-3",
      .aria_label = "Release channel",
  });
}
