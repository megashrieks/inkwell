Virtualized scroll region for chat transcripts and append-only event logs. `MessageScroller` is a thin wrapper around `VirtualList` (`ui/virtual_list.h`) that fixes `stick_to_bottom = true` and `role = "log"`, pinning the viewport to the newest entry at index `count - 1` until the user scrolls up and automatically re-pinning when they return to the bottom.

Pass a bounded height in `classes` (such as `"h-64"` or `"flex-1 min-h-0"`) so the viewport can scroll; without a height constraint the scroller expands to fit all measured rows. The example below pairs `MessageScroller` with `Message`, `MessageContent`, `MessageHeader`, `MessageAlign`, `Bubble`, `BubbleContent`, `BubbleVariant`, `BubbleAlign`, `Str`, `u64`, `u32`, and `IW_COUNT` from `ui/components/message.h` and `ui/components/bubble.h`.

## MessageScrollerProps

Configuration forwarded to `VirtualList` with `stick_to_bottom = true` and `role = "log"`:

- `count`: total number of rows in oldest-first order (`0` by default; `count - 1` is the newest entry at the bottom).
- `row`: `Fn<Node*(u32)>` building the node for row index `i` (only visible rows plus overscan are built).
- `key`: `Fn<u64(u32)>` returning a stable ID for row `i` (defaults to the index). Supply a stable message ID when prepending older history so existing rows keep their scroll anchor and state.
- `recycle`: reuses offscreen DOM slots as the user scrolls (`true` by default). Set `false` alongside a stable `key` when individual rows mount components with local hooks.
- `version`: monotonic revision number (`0` by default). Bump `version` when existing row contents change in place; appending new rows by increasing `count` does not require bumping `version`.
- `classes`: utility classes applied to the scrollable viewport (include a bounded height such as `"h-64"` or `"flex-1 min-h-0"`).
- `handle`: optional `VirtualListHandle` (`ui/virtual_list.h`) for programmatic scrolling or querying scroll position.
- `aria_label`: accessible name for the `role="log"` region (for example `"Release channel"`).

## MessageScroller

Plain builder (call directly without `component`) that forwards `MessageScrollerProps` to `VirtualList` with `stick_to_bottom = true` and `role = "log"`. Mounting starts scrolled to the bottom; appending rows advances the scroll position automatically while the user remains at the bottom, and scrolling upward pauses auto-follow until they scroll back down.

## type_MessageScrollerProps.inc alt="Bordered scrollable chat log showing the newest messages pinned at the bottom: Alex on the left, Maya on the left, You on the right in a primary bubble, and Alex cutting the release tag at the bottom" width=440

Renders a bounded `h-64` release channel using `MessageScroller` with six `Message` and `Bubble` entries keyed by stable message IDs. Because `stick_to_bottom` is fixed on, the newest message at the end of the array starts pinned at the bottom of the viewport.
