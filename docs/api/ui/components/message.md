# `ui/components/message.h`

Layout primitives for chat and thread messages: an outer vertical `MessageGroup`, a directional `Message` row (`group/message`) with optional `MessageAvatar`, and a `MessageContent` column holding `MessageHeader`, bubbles (`ui/components/bubble.h`), and `MessageFooter`.

All six builders are plain template functions (call them directly without `component`). `Message` sets `data-align="start"` or `data-align="end"` and creates the named `group/message` scope so child slots coordinate layout automatically without repeating alignment props on every child. The examples below pair these primitives with `Avatar` and `AvatarFallback` from `ui/components/avatar.h`, `Bubble`, `BubbleGroup`, `BubbleContent`, `BubbleVariant`, and `BubbleAlign` from `ui/components/bubble.h`, and `el` with `Tag::Span`.

```cpp
enum class MessageAlign : u8 {
  Start, End
};
```

Horizontal alignment of a `Message` row:

- `MessageAlign::Start` (`data-align="start"`): incoming message layout running left-to-right (start-to-end in RTL), with avatar on the leading edge and left-aligned metadata.
- `MessageAlign::End` (`data-align="end"`): outgoing message layout reversing row order (`flex-row-reverse`), aligning `data-slot` children inside `MessageContent` to `self-end`, and right-aligning `MessageFooter`.

Example (`type_MessageAlign.inc`):

```cpp
#include "ui/components/message.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

constexpr auto example = MessageAlign::Start;
```

Assigns `MessageAlign::Start`, the default `MessageProps::align` value that keeps incoming turns on the leading edge (`data-align="start"`). Switch to `MessageAlign::End` for outgoing turns so the row reverses and metadata aligns to the trailing edge.

```cpp
struct MessageProps {
  MessageAlign align = MessageAlign::Start;
  Str classes;
};
```

Configuration for `Message`:

- `align`: `MessageAlign` controlling row direction and child alignment (`MessageAlign::Start` by default).
- `classes`: utility classes merged after `kMessage` (`group/message relative flex w-full min-w-0 select-text gap-2 text-sm data-[align=end]:flex-row-reverse`).

Example (`type_MessageProps.inc`):

```cpp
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
```

Combines `MessageAlign::Start` and `MessageAlign::End` rows inside a `MessageGroup`, showing how `Message` reverses the avatar and bubble order automatically on outgoing turns while keeping text selectable.

```cpp
struct MessagePartProps {
  Str classes;
};
```

Props shared by `MessageGroup`, `MessageAvatar`, `MessageContent`,
`MessageHeader`, and `MessageFooter`. Its single `classes` field (default
empty) appends utility classes after each part's built-in layout or typography
classes so yours win on conflict. Pass `{}` for defaults or
`{.classes = "..."}` to override spacing or padding.

```cpp
template<typename... C> Node* MessageGroup(const MessagePartProps& p, C&&... children);
```

Plain builder emitting `<div data-slot="message-group">` styled with `kMessageGroup` (`flex min-w-0 flex-col gap-2`). Stacks consecutive `Message` turns vertically with 8 px (`gap-2`) spacing and `min-w-0` so inner bubbles wrap cleanly inside flex parents.

Example (`MessageGroup.inc`):

```cpp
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
```

Stacks two incoming turns (`Maya` and `Alex`) and one outgoing reply inside `MessageGroup`. The container's `gap-2` class gives each turn uniform 8 px vertical separation without putting margin utilities on individual `Message` rows.

```cpp
template<typename... C> Node* Message(const MessageProps& p, C&&... children);
```

Plain builder emitting `<div data-slot="message" data-align="start|end">`. Establishes the `group/message` container with selectable text (`select-text`) and 8 px (`gap-2`) spacing between `MessageAvatar` and `MessageContent`, reversing row order when `align` is `MessageAlign::End`.

Example: `type_MessageProps.inc`, above.

```cpp
template<typename... C> Node* MessageAvatar(const MessagePartProps& p, C&&... children);
```

Plain builder emitting `<div data-slot="message-avatar">` styled with `kMessageAvatar` (`flex w-fit min-w-8 shrink-0 items-center justify-center self-end overflow-hidden rounded-full bg-muted`). Anchors the avatar to the bottom of the row and automatically shifts up 32 px (`-translate-y-8`) when the enclosing `Message` contains a `MessageFooter`, keeping the avatar aligned with the bubble instead of the footer.

Example (`MessageAvatar.inc`):

```cpp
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
```

Contrasts `MessageAvatar` with and without a sibling `MessageFooter`: in the first turn the avatar rests flush with the bubble bottom, while in the second turn `group-has-data-[slot=message-footer]/message:-translate-y-8` lifts it 32 px to stay beside the bubble.

```cpp
template<typename... C> Node* MessageContent(const MessagePartProps& p, C&&... children);
```

Plain builder emitting `<div data-slot="message-content">` styled with `kMessageContent` (`flex w-full min-w-0 flex-col gap-2.5 wrap-break-word`). Fills the row width, stacks `MessageHeader`, bubbles, and `MessageFooter` with 10 px (`gap-2.5`) spacing, breaks long words cleanly, and aligns direct `data-slot` children to `self-end` inside `MessageAlign::End` rows.

Example (`MessageContent.inc`):

```cpp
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
```

Uses `MessageContent` to stack a `MessageHeader`, a multi-bubble `BubbleGroup`, and a `MessageFooter` on an incoming turn, paired with an outgoing turn where `MessageAlign::End` automatically aligns direct `data-slot` children to `self-end`.

```cpp
template<typename... C> Node* MessageHeader(const MessagePartProps& p, C&&... children);
```

Plain builder emitting `<div data-slot="message-header">` styled with `kMessageHeader` (`flex max-w-full min-w-0 items-center px-3 text-xs font-medium text-muted-foreground`). Displays sender names or timestamps above a bubble (pass a `gap-*` class when placing multiple spans inside) and automatically removes horizontal padding (`px-0`) when the message contains a `BubbleVariant::Ghost` bubble so header text aligns flush with unpadded content.

Example (`MessageHeader.inc`):

```cpp
#include "ui/components/bubble.h"
#include "ui/components/message.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return MessageGroup({.classes = "w-full"},
      Message({.align = MessageAlign::Start},
          MessageContent({},
              MessageHeader({.classes = "gap-1.5"}, el(Tag::Span, "", "Maya"), el(Tag::Span, "text-muted-foreground/70", "11:02")),
              Bubble({.variant = BubbleVariant::Muted},
                  BubbleContent({}, "Filled bubbles keep 12 px horizontal padding on the header.")))),
      Message({.align = MessageAlign::Start},
          MessageContent({},
              MessageHeader({.classes = "gap-1.5"}, el(Tag::Span, "", "Assistant"), el(Tag::Span, "text-muted-foreground/70", "11:03")),
              Bubble({.variant = BubbleVariant::Ghost},
                  BubbleContent({}, "Ghost bubbles drop header padding to 0 so sender text aligns flush.")))));
}
```

Shows `MessageHeader`'s automatic padding adjustment inside `group/message`: above `BubbleVariant::Muted` it keeps `px-3` to align with the bubble's inner text, while above `BubbleVariant::Ghost` it collapses to `px-0` so sender text sits flush.

```cpp
template<typename... C> Node* MessageFooter(const MessagePartProps& p, C&&... children);
```

Plain builder emitting `<div data-slot="message-footer">` styled with `kMessageFooter` (`flex max-w-full min-w-0 items-center px-3 text-xs font-medium text-muted-foreground`). Renders delivery state or timestamps below a bubble, collapses horizontal padding to `px-0` for ghost bubbles, and right-aligns (`justify-end`) inside `MessageAlign::End` messages.

Example (`MessageFooter.inc`):

```cpp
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
```

Displays `MessageFooter` under both an incoming (`Sent 14:20`, aligned to the leading edge) and outgoing (`Read 14:22`, automatically aligned to the trailing edge via `group-data-[align=end]/message:justify-end`) message turn inside `MessageGroup`.
