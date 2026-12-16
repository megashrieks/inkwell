A bubble holds one message of a conversation, as in a chat app: the words of
the message in a box with rounded corners and a color of its own. Messages
from other people sit on the left, and your own on the right. `Bubble` builds
a bubble, and `BubbleContent` builds the box inside it that holds the words:
`Bubble({}, BubbleContent({}, "See you at 3."))` is one message on
the left, in the theme's main color. The props of `Bubble`, between the
`{}`, choose the colors and the side, as `BubbleProps` explains.

The bubble itself is a frame around its children. It gives the box inside it
its colors, and holds the reactions to the message, like a heart that hangs
under the box, which `BubbleReactions` builds. `BubbleGroup` puts messages
that come one after another closer together. Each of these functions builds
its element and returns the node at once. After its props struct come its
children, in order.

## BubbleVariant

The colors of the box inside a bubble:

| Variant | Looks like | Use it for |
|---|---|---|
| `Default` | A fill in the theme's main color | Your own messages |
| `Secondary` | A soft fill | Your own messages, where the main color is too strong |
| `Muted` | A quiet fill, close to the color of the page | Messages from other people |
| `Tinted` | No fill today, only its words, as explained below | A reply the person can pick, like a suggested answer |
| `Outline` | A thin border, on the page color | A message that is not sent yet, like a draft |
| `Ghost` | No fill, no border and no space around the words | A long answer that should read like the page around it |
| `Destructive` | A faint red fill, with red words | A message that could not be sent |

A `Ghost` bubble may be as wide as the column it is in. The others stop at 80
percent of it, as `Bubble` explains. `Count` is not a look. It is the number
of looks, 7.

`Tinted` is meant to fill the box with a soft shade of the theme's main
color. Its class makes that shade out of the main color, as in
`bg-[oklch(from_var(--primary)_0.93_calc(c*0.4)_h)]`, and the library cannot
read a color written that way yet, so the box gets no fill at all. Until it
can, use `Secondary` for a reply the person can pick, as the example
`BubbleContentAs.inc` does.

## type_BubbleVariant.inc

This example shows `BubbleVariant` at work, through `bubble_classes`, which
is explained further down. `bubble_classes` takes a variant and returns the
classes of a bubble with that look, as one string. Here it returns the
classes of a secondary bubble: first the classes that every bubble has, like
`flex` and `max-w-[80%]`, then the ones that color the box inside it, like
`*:data-[slot=bubble-content]:bg-secondary`. That class reads: on each child,
`*`, whose `data-slot` is `bubble-content`, set the background to the
secondary color. `BubbleContent` gives its box that `data-slot`, so the color
reaches the box and nothing else.

## BubbleAlign

The side a bubble sits on: `Start`, the left, for messages from other people,
or `End`, the right, for your own. A bubble moves to the right only inside a
column, a box with the classes `flex flex-col`, as in every example on this
page: `End` gives the bubble the class `self-end`, which puts a child of such
a column at its right edge. `Count` is the number of sides, 2.

## type_BubbleAlign.inc

This example only names a side, `BubbleAlign::Start`. It is also the side of
a bubble whose props name none, so `Bubble({}, ...)` and
`Bubble({.align = BubbleAlign::Start}, ...)` both sit on the left.

## BubbleReactionsSide

The edge of the box that reactions hang from: `Top` or `Bottom`. Either way,
a quarter of the reactions' height overlaps the box, and the other three
quarters hang outside it. `Count` is the number of edges, 2.

## type_BubbleReactionsSide.inc

This example only names an edge, `BubbleReactionsSide::Top`. Reactions hang
from the bottom edge unless their props name `Top`:
`BubbleReactions({.side = BubbleReactionsSide::Top}, ...)` hangs them
from the top of the box, so leave the room above the bubble instead, with
`pt-6`, 24 px, on the column: the pill and its ring reach 21 px above the
box.

## BubbleProps

Everything about one bubble. Name only the fields you change, as in
`{.variant = BubbleVariant::Muted}`:

| Field | What it does | Default |
|---|---|---|
| `variant` | The colors of the box, from `BubbleVariant` | `Default` |
| `align` | The side, from `BubbleAlign` | `Start` |
| `classes` | Your own classes, added after the bubble's. Where the two set the same thing, yours win: `"max-w-full"` lets a bubble be as wide as its column, instead of 80 percent of it | none |

To name two fields, name them in the order of the table:
`{.variant = BubbleVariant::Secondary, .align = BubbleAlign::End}`. C++ does
not compile them the other way around.

## type_BubbleProps.inc alt="Two chat bubbles: on the left, Are the drafts ready? on a quiet fill, and below it on the right, Yes, all three of them. on the theme's main color"

Two messages, one from each side. `div("flex w-80 flex-col gap-4", ...)`
is the column they sit in: `div` builds a plain box, with its classes
first and its children after them. `flex flex-col` stacks the children from
top to bottom, `w-80` makes the column 320 px wide, and `gap-4` leaves 16 px
between them. The first bubble is `Muted` and keeps the default side,
`Start`. The second keeps the default colors and sits at the `End`. Each box
is as wide as its words, plus 12 px on each side.

## BubbleReactionsProps

Where the reactions of a message go. Name only the fields you change, as in
`{.align = BubbleAlign::Start}`:

| Field | What it does | Default |
|---|---|---|
| `align` | `Start` puts the reactions 12 px in from the left edge of the bubble, and `End` 12 px in from its right edge | `End` |
| `side` | The edge they hang from, from `BubbleReactionsSide` | `Bottom` |
| `classes` | Your own classes, added after the reactions'. Where the two set the same thing, yours win: `"bg-card"` gives them the color of a card instead of the muted color | none |

## type_BubbleReactionsProps.inc alt="A chat bubble on the right in the theme's main color, The new cover is ready., with a small rounded pill hanging from its bottom edge near the left, holding a heart and the number 2"

A message with one reaction: a heart, and 2 for the two people who sent it.
`BubbleReactions`, explained at the end of this page, builds the small
rounded pill around them, which hangs from the bottom of the box, 12 px in
from its left edge because of `{.align = BubbleAlign::Start}`.
`icon("size-3.5", icons::Heart)` draws the heart, 14 px wide. `icon`
takes classes and an icon from `ui/icons.h`, which is why the example
includes that header.

The pill hangs 18 px below the box, out of the bubble, and its 3 px ring
reaches 21 px. Nothing moves out of its way. The column has `pb-6`, 24 px of
space at its bottom, so that the pill covers nothing under it. Between two
messages, a `gap-6` does the same.

## bubble_classes

Returns the classes of a bubble with the given variant, as one string.
`Bubble` calls it for you, so you need it only for a bubble that must be
another element, like a list item in a list of messages:
`el(Tag::Li, bubble_classes(BubbleVariant::Muted), BubbleContent({}, "Hi"))`.
`el` builds an element of the tag you name, here `Tag::Li`, with the
classes after it and then what goes inside.

All 7 strings are made when your program compiles. A call only looks one up.

## BubblePartProps

Props shared by `BubbleGroup`, `BubbleContent`, and `BubbleContentAs`. Its
single `classes` field (default empty) appends utility classes after the
part's built-in styles so yours win where both set the same property. Pass
`{}` for defaults or `{.classes = "whitespace-pre-line"}` to customize text
wrapping, width, or spacing.

## BubbleGroup

Builds a group of messages that come one after another from the same person,
and returns its node. Inside a group, the messages are 8 px apart, closer
than the space you leave between groups, so a reader sees them as one turn of
the conversation. Its first argument is a `BubblePartProps`, and
after that come the bubbles.

## BubbleGroup.inc alt="Three chat bubbles: on the left, When does the meeting start? on a quiet fill, and below it on the right, two bubbles close together in the theme's main color, I moved it to the afternoon. and It starts at 3 now."

A question, and an answer in two messages. The column leaves 24 px between
its children, with `gap-6`, and the group leaves 8 px between its two
messages, so the two answers read as one turn. Both sit at the `End`: a group
does not choose a side for its bubbles, and each one names its own.

## Bubble

Builds a bubble and returns its node. After the props come its children: a
`BubbleContent`, and `BubbleReactions` if the message has any. A bubble is as
wide as what it holds, and at most 80 percent of the column it is in, so a
long message goes on in more lines instead of across the whole column. Its
children stack from top to bottom, 4 px apart, so a bubble with two boxes
shows one message in two parts. A person can select its words with the
pointer, to copy them.

## BubbleContentAs

Builds the box of a bubble as the element you name, and returns its node:
`Tag::Button` makes a message the person can press, and `Tag::A` a link.
After the tag comes a `BubblePartProps` struct, then the words. A box that is
a button or a link changes its color a little while the pointer is over it,
and gets a 3 px ring while it has the keyboard focus. Its words start at its
left edge, as in other messages, and not in the middle as on a button.

## BubbleContentAs.inc alt="Two chat bubbles: on the left, How can I help you today? on a quiet fill, and below it on the right, I forgot my password on a soft fill"

A suggested reply, as a help chat offers one: a `Secondary` box that the
person can press, built as a `Tag::Button`. `use_state(false)` keeps one
`bool` for the example, whether the reply is sent, and `sent.get()` reads it.
While it is `false`, the reply is the button. `->on_click`, on the node that
`BubbleContentAs` returns, runs `sent.set(true)` when the button is clicked,
or pressed with Enter or Space. `set` stores the new value and draws the
example again, and this time the reply is a sent message: a `BubbleContent`
in the default colors. The picture shows the reply before the click.

## BubbleContent

Builds the box of a bubble, with the words of the message, and returns its
node. Its first argument is a `BubblePartProps` struct, and the
words come after it. The box is as wide as its words, plus 12 px on each side, and at most
as wide as the bubble. Its corners are rounded by 13 px, and its words are
14 px, on lines about 23 px tall, a little more than other text has, so a
long message is easy to read. A word too long for the box, like a long web
address, breaks onto the next line instead of running out of the box.

## BubbleContent.inc alt="A chat bubble on a soft fill, with four lines: The list for Saturday:, bread, milk and two lemons"

A message of several lines. `\n` in the words starts a new line, but only
because of the class `whitespace-pre-line`: without it, the box would join
the lines with spaces, as a paragraph does.

## BubbleReactions

Builds the reactions to a message, and returns its node: a small pill with
round ends, in the muted color, that hangs from an edge of the box. Put it in
the `Bubble`, after the `BubbleContent`. After its props comes what it
shows, like an icon and a number, in a row, 4 px apart. A 3 px ring in the
color of a card goes around the pill, to set it apart from the box under it.
The pill is drawn over the box and over whatever is next to it, so leave
room for it, as the example `type_BubbleReactionsProps.inc` does with
`pb-6`. A button inside the pill fills it to its edges.
