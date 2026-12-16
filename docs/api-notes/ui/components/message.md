Layout primitives for chat and thread messages: an outer vertical `MessageGroup`, a directional `Message` row (`group/message`) with optional `MessageAvatar`, and a `MessageContent` column holding `MessageHeader`, bubbles (`ui/components/bubble.h`), and `MessageFooter`.

All six builders are plain template functions (call them directly without `component`). `Message` sets `data-align="start"` or `data-align="end"` and creates the named `group/message` scope so child slots coordinate layout automatically without repeating alignment props on every child. The examples below pair these primitives with `Avatar` and `AvatarFallback` from `ui/components/avatar.h`, `Bubble`, `BubbleGroup`, `BubbleContent`, `BubbleVariant`, and `BubbleAlign` from `ui/components/bubble.h`, and `el` with `Tag::Span`.

## MessageAlign

Horizontal alignment of a `Message` row:

- `MessageAlign::Start` (`data-align="start"`): incoming message layout running left-to-right (start-to-end in RTL), with avatar on the leading edge and left-aligned metadata.
- `MessageAlign::End` (`data-align="end"`): outgoing message layout reversing row order (`flex-row-reverse`), aligning `data-slot` children inside `MessageContent` to `self-end`, and right-aligning `MessageFooter`.

## type_MessageAlign.inc

Assigns `MessageAlign::Start`, the default `MessageProps::align` value that keeps incoming turns on the leading edge (`data-align="start"`). Switch to `MessageAlign::End` for outgoing turns so the row reverses and metadata aligns to the trailing edge.

## MessageProps

Configuration for `Message`:

- `align`: `MessageAlign` controlling row direction and child alignment (`MessageAlign::Start` by default).
- `classes`: utility classes merged after `kMessage` (`group/message relative flex w-full min-w-0 select-text gap-2 text-sm data-[align=end]:flex-row-reverse`).

## Message

Plain builder emitting `<div data-slot="message" data-align="start|end">`. Establishes the `group/message` container with selectable text (`select-text`) and 8 px (`gap-2`) spacing between `MessageAvatar` and `MessageContent`, reversing row order when `align` is `MessageAlign::End`.

## type_MessageProps.inc alt="Two chat turns: an incoming message on the left from Maya at 09:41 with an MR avatar and muted bubble, followed by an outgoing message on the right with a YO avatar, primary bubble, and Read 09:42 footer" width=440

Combines `MessageAlign::Start` and `MessageAlign::End` rows inside a `MessageGroup`, showing how `Message` reverses the avatar and bubble order automatically on outgoing turns while keeping text selectable.

## MessagePartProps

Props shared by `MessageGroup`, `MessageAvatar`, `MessageContent`,
`MessageHeader`, and `MessageFooter`. Its single `classes` field (default
empty) appends utility classes after each part's built-in layout or typography
classes so yours win on conflict. Pass `{}` for defaults or
`{.classes = "..."}` to override spacing or padding.

## MessageGroup

Plain builder emitting `<div data-slot="message-group">` styled with `kMessageGroup` (`flex min-w-0 flex-col gap-2`). Stacks consecutive `Message` turns vertically with 8 px (`gap-2`) spacing and `min-w-0` so inner bubbles wrap cleanly inside flex parents.

## MessageGroup.inc alt="Three vertically stacked chat turns spaced evenly in a MessageGroup: incoming bubbles from Maya and Alex on the left, and an outgoing primary bubble Tagging v1.4 now on the right" width=440

Stacks two incoming turns (`Maya` and `Alex`) and one outgoing reply inside `MessageGroup`. The container's `gap-2` class gives each turn uniform 8 px vertical separation without putting margin utilities on individual `Message` rows.

## MessageAvatar

Plain builder emitting `<div data-slot="message-avatar">` styled with `kMessageAvatar` (`flex w-fit min-w-8 shrink-0 items-center justify-center self-end overflow-hidden rounded-full bg-muted`). Anchors the avatar to the bottom of the row and automatically shifts up 32 px (`-translate-y-8`) when the enclosing `Message` contains a `MessageFooter`, keeping the avatar aligned with the bubble instead of the footer.

## MessageAvatar.inc alt="Two incoming messages with avatars: top row without a footer keeps the MR avatar flush with the bubble bottom, while bottom row with Delivered 10:04 shifts the AL avatar up beside the bubble" width=440

Contrasts `MessageAvatar` with and without a sibling `MessageFooter`: in the first turn the avatar rests flush with the bubble bottom, while in the second turn `group-has-data-[slot=message-footer]/message:-translate-y-8` lifts it 32 px to stay beside the bubble.

## MessageContent

Plain builder emitting `<div data-slot="message-content">` styled with `kMessageContent` (`flex w-full min-w-0 flex-col gap-2.5 wrap-break-word`). Fills the row width, stacks `MessageHeader`, bubbles, and `MessageFooter` with 10 px (`gap-2.5`) spacing, breaks long words cleanly, and aligns direct `data-slot` children to `self-end` inside `MessageAlign::End` rows.

## MessageContent.inc alt="Incoming message content stacking Maya header, two muted bubbles in a BubbleGroup, and 10:12 footer, followed by an outgoing message whose primary bubble and Read 10:13 footer align to the right" width=440

Uses `MessageContent` to stack a `MessageHeader`, a multi-bubble `BubbleGroup`, and a `MessageFooter` on an incoming turn, paired with an outgoing turn where `MessageAlign::End` automatically aligns direct `data-slot` children to `self-end`.

## MessageHeader

Plain builder emitting `<div data-slot="message-header">` styled with `kMessageHeader` (`flex max-w-full min-w-0 items-center px-3 text-xs font-medium text-muted-foreground`). Displays sender names or timestamps above a bubble (pass a `gap-*` class when placing multiple spans inside) and automatically removes horizontal padding (`px-0`) when the message contains a `BubbleVariant::Ghost` bubble so header text aligns flush with unpadded content.

## MessageHeader.inc alt="Two incoming messages: Maya 11:02 above a padded muted bubble keeps 12 px header indent, while Assistant 11:03 above an unpadded ghost bubble aligns flush with the left edge" width=440

Shows `MessageHeader`'s automatic padding adjustment inside `group/message`: above `BubbleVariant::Muted` it keeps `px-3` to align with the bubble's inner text, while above `BubbleVariant::Ghost` it collapses to `px-0` so sender text sits flush.

## MessageFooter

Plain builder emitting `<div data-slot="message-footer">` styled with `kMessageFooter` (`flex max-w-full min-w-0 items-center px-3 text-xs font-medium text-muted-foreground`). Renders delivery state or timestamps below a bubble, collapses horizontal padding to `px-0` for ghost bubbles, and right-aligns (`justify-end`) inside `MessageAlign::End` messages.

## MessageFooter.inc alt="Incoming muted bubble with left-aligned Sent 14:20 footer on top, and outgoing primary bubble with right-aligned Read 14:22 footer on the bottom" width=440

Displays `MessageFooter` under both an incoming (`Sent 14:20`, aligned to the leading edge) and outgoing (`Read 14:22`, automatically aligned to the trailing edge via `group-data-[align=end]/message:justify-end`) message turn inside `MessageGroup`.
