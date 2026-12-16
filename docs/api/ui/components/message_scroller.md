# `ui/components/message_scroller.h`

Virtualized scroll region for chat transcripts and append-only event logs. `MessageScroller` is a thin wrapper around `VirtualList` (`ui/virtual_list.h`) that fixes `stick_to_bottom = true` and `role = "log"`, pinning the viewport to the newest entry at index `count - 1` until the user scrolls up and automatically re-pinning when they return to the bottom.

Pass a bounded height in `classes` (such as `"h-64"` or `"flex-1 min-h-0"`) so the viewport can scroll; without a height constraint the scroller expands to fit all measured rows. The example below pairs `MessageScroller` with `Message`, `MessageContent`, `MessageHeader`, `MessageAlign`, `Bubble`, `BubbleContent`, `BubbleVariant`, `BubbleAlign`, `Str`, `u64`, `u32`, and `IW_COUNT` from `ui/components/message.h` and `ui/components/bubble.h`.

```cpp
struct MessageScrollerProps {
  u32 count = 0;
  Fn<Node*(u32)> row{};
  Fn<u64(u32)> key{};
  bool recycle = true;
  u64 version = 0;
  Str classes;
  VirtualListHandle handle{};
  Str aria_label;
};
```

Configuration forwarded to `VirtualList` with `stick_to_bottom = true` and `role = "log"`:

- `count`: total number of rows in oldest-first order (`0` by default; `count - 1` is the newest entry at the bottom).
- `row`: `Fn<Node*(u32)>` building the node for row index `i` (only visible rows plus overscan are built).
- `key`: `Fn<u64(u32)>` returning a stable ID for row `i` (defaults to the index). Supply a stable message ID when prepending older history so existing rows keep their scroll anchor and state.
- `recycle`: reuses offscreen DOM slots as the user scrolls (`true` by default). Set `false` alongside a stable `key` when individual rows mount components with local hooks.
- `version`: monotonic revision number (`0` by default). Bump `version` when existing row contents change in place; appending new rows by increasing `count` does not require bumping `version`.
- `classes`: utility classes applied to the scrollable viewport (include a bounded height such as `"h-64"` or `"flex-1 min-h-0"`).
- `handle`: optional `VirtualListHandle` (`ui/virtual_list.h`) for programmatic scrolling or querying scroll position.
- `aria_label`: accessible name for the `role="log"` region (for example `"Release channel"`).

```cpp
inline Node* MessageScroller(const MessageScrollerProps& p);
```

Plain builder (call directly without `component`) that forwards `MessageScrollerProps` to `VirtualList` with `stick_to_bottom = true` and `role = "log"`. Mounting starts scrolled to the bottom; appending rows advances the scroll position automatically while the user remains at the bottom, and scrolling upward pauses auto-follow until they scroll back down.

Example (`type_MessageScrollerProps.inc`):

```cpp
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
```

Renders a bounded `h-64` release channel using `MessageScroller` with six `Message` and `Bubble` entries keyed by stable message IDs. Because `stick_to_bottom` is fixed on, the newest message at the end of the array starts pinned at the bottom of the viewport.
