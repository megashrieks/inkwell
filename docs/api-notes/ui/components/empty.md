An empty state fills a space that has nothing to show yet: a folder with no
notes, an inbox that is clear, or a search with no matches. `Empty` builds the
centered box, and inside it go two parts from top to bottom:

- `EmptyHeader`, which holds an `EmptyMedia` stamp (an icon or an avatar), an
  `EmptyTitle` and an `EmptyDescription` under it.
- `EmptyContent`, an optional group below the header for action buttons, a
  search field or a link.

All six builders are plain functions. Each builds its element and returns the
node at once, so you call it yourself without `component`. Every builder except
`EmptyMedia` takes an `EmptyPartProps` struct (`{}` or
`{.classes = "..."}`), and what goes inside; `EmptyMedia` takes an
`EmptyMediaProps` struct with `.variant` and `.classes`. Your classes are
added after the part's own, and where both set the same thing, yours win:
`Empty({.classes = "border border-dashed"}, ...)` adds a dashed border
around the box. An empty state keeps no state of its own: it shows for as
long as your code builds it.

## EmptyMediaVariant

The two ways an `EmptyMedia` box can hold its child:

| Variant | Looks like | Use it for |
|---|---|---|
| `Default` | A plain centered wrapper with no background or fixed size | Something that already has its own shape, such as an `Avatar` or a large drawing |
| `Icon` | A soft rounded pill, 48 px wide and 36 px tall, that sizes a bare icon inside it to 20 px | A single icon from `ui/icons.h`, such as a folder or a bell |

`Count` is not a look. It is the number of looks, 2; pass only `Default` or
`Icon`.

## type_EmptyMediaVariant.inc

`empty_media_classes`, above, turns an `EmptyMediaVariant` into the
classes for that variant as one string. Here it returns the classes for
`EmptyMediaVariant::Icon`: the shared layout classes (`flex`, `shrink-0`,
`items-center`, `justify-center`, `mb-1`, and icon rules) followed by the pill
shape and colors (`h-9 w-12 rounded-full bg-accent text-accent-foreground`)
and the 20 px icon size rule.

## empty_media_classes

Returns the classes of an `EmptyMedia` with the given variant, as one string.
`EmptyMedia` calls it for you, so you need it only for an element of your own
that should wear the same media box without `EmptyMedia`'s `data-slot` and
`data-variant` attributes. Both strings are built when your program compiles,
so a call only looks one up. Pass `Default` or `Icon`, not `Count`.

## EmptyPartProps

Props shared by `Empty`, `EmptyHeader`, `EmptyTitle`, `EmptyDescription`, and
`EmptyContent`. Its single `classes` field (default empty) appends utility
classes after the part's built-in styles so yours win where both set the same
property. Pass `{}` for defaults or `{.classes = "border border-dashed"}` to
add borders, fills, or custom sizing.

## Empty

Builds the centered container of an empty state and returns its node. It fills
the available space (`flex-1`), shrinks cleanly inside a narrow parent
(`min-w-0`), centers its children vertically and horizontally with centered
text, rounds its corners by 13 px, and puts 20 px of space between its direct
children (such as `EmptyHeader` and `EmptyContent`).

Its inner padding grows with the window width: 20 px at the left and right and
28 px above and below when the window is under 768 px wide, and 32 px at the
left and right and 40 px above and below from 768 px up. `Empty` draws no
border and no background of its own, and inherits its title text color from
the surface around it; pass classes such as `"border border-dashed"` or
`"bg-card"` when you want a frame or fill.

## Empty.inc alt="A dashed box with rounded corners centered around a soft pill holding a folder icon, the bold title No folders yet, two muted lines reading Create a folder to group related notes, or bring one in from another device., and two buttons side by side: a filled New folder button and an outline Import button" width=460

A full empty state with both parts inside a dashed border. `Empty` gets
`"border border-dashed"` for the outline, and its two children sit 20 px apart.
`EmptyHeader` holds the folder icon (`icon("", icons::Folder)`, from
`ui/icons.h`) inside an `EmptyMedia` pill, the title and the description.
`EmptyContent` holds a row (`div("flex gap-2", ...)`, 8 px between items)
with two `Button` calls from `ui/components/button.h`: a filled primary button
(`{}`) and an outline button (`ButtonVariant::Outline`). The picture gives the
box 460 px of width.

## EmptyHeader

Builds the top reading column of an empty state and returns its node. It fills
its parent up to 448 px wide (`max-w-[28rem]`), centers its children in a
column, and puts 6 px of space between them. Put `EmptyMedia`, `EmptyTitle`
and `EmptyDescription` inside it, in that order.

## EmptyHeader.inc alt="A bordered box with rounded corners holding a soft pill with an inbox icon, the bold title Inbox is clear, and the muted line Messages from your team show up here as they arrive." width=420

An empty state with only a header and no action below it, for a view where the
reader has nothing to do. `Empty` takes `"border"` for a solid thin frame, and
`EmptyHeader` centers the inbox icon (`icons::Inbox`), the title and the
description.

## EmptyMediaProps

Configuration for `EmptyMedia`:

| Field | What it does | Default |
|---|---|---|
| `variant` | Wrapper style from `EmptyMediaVariant`: `Default` leaves the child's own shape untouched, while `Icon` frames it in a 48 x 36 px accent pill and sizes bare icons to 20 px | `EmptyMediaVariant::Default` |
| `classes` | Extra utility classes merged after the variant's built-in classes | none |

## EmptyMedia

Builds the media stamp at the top of an `EmptyHeader` and returns its node.
Its first argument is an `EmptyMediaProps` struct (`{}` or
`{.variant = EmptyMediaVariant::Icon}`), followed by the media child. It adds
4 px of space below itself (`mb-1`), giving 10 px between the media and the
title inside `EmptyHeader`'s 6 px gap. Icons inside do not shrink and pass
pointer events through to whatever surrounds them.

With `EmptyMediaVariant::Icon`, the box is a 48 px by 36 px pill on the soft
accent fill, and any bare icon inside (`icon("", ...)`) is sized to 20 px;
give the icon its own `size-*` class to override that. With
`EmptyMediaVariant::Default`, the box adds no pill and no size, so an `Avatar`
or custom icon keeps its own look.

## EmptyMedia.inc alt="Two bordered empty boxes side by side. The left box has a soft pill holding a bell icon over the bold title No alerts and the muted line Mentions show up here. The right box has a rounded square avatar holding the letters AL over the bold title No replies from Ana and the muted line Replies from her show up here." width=560

Both variants of `EmptyMedia` side by side in a two-column grid
(`div("grid grid-cols-2 gap-4", ...)`, 16 px between the two boxes). On the
left, `EmptyMediaVariant::Icon` puts `icons::Bell` inside the soft rounded
pill at 20 px. On the right, `EmptyMediaVariant::Default` wraps an `Avatar`
and `AvatarFallback` from `ui/components/avatar.h` directly, with no pill
around the avatar.

## EmptyTitle

Builds the heading of an empty state and returns its node: 20 px semibold
words (`text-xl font-semibold`, on a 28 px line) that wrap onto another line
when needed and take their text color from the surface around `Empty`. Put it
in an `EmptyHeader`, after `EmptyMedia`.

## EmptyTitle.inc alt="A bordered box with rounded corners holding a soft pill with a magnifying glass icon, the bold title No matching notes, and two muted lines reading No note holds the word archive. Try another word or clear the filter." width=420

An empty search view with `icons::Search` in the pill, `EmptyTitle` naming the
state in 20 px semibold words, and `EmptyDescription` explaining what to try
next underneath.

## EmptyDescription

Builds the explanatory text under the title and returns its node: 14 px words
on a 24 px line (`leading-6`), in the softer muted color, wrapping across lines
inside the header's 448 px limit. Any direct link child (`Tag::A`) inside it
is underlined 2 px below the baseline and shifts to the full text color on
hover. Put it in an `EmptyHeader`, after `EmptyTitle`.

## EmptyDescription.inc alt="A bordered box with rounded corners holding a soft pill with a bookmark icon, the bold title No saved pages, and a muted line reading Import bookmarks, or save a page from the toolbar. with Import bookmarks underlined" width=420

An `EmptyDescription` that mixes an inline link with plain text.
`el(Tag::A, "", "Import bookmarks")->attr("href", "#import")` builds the
link (`el` takes a tag, classes and children). Because the link is a direct
child of `EmptyDescription`, it gets the underline and hover color without
extra classes. The second piece starts with a comma so no space sits at the
boundary between the two inline children.

## EmptyContent

Builds the action group below the header and returns its node: a centered
column up to 448 px wide (`max-w-[28rem]`), with 12 px of space between its
children and a 14 px base text size. Put buttons, a secondary link or a small
form inside it, directly under `EmptyHeader` inside `Empty`.

## EmptyContent.inc alt="A bordered box with rounded corners holding a soft pill with a cloud icon, the bold title Backups are off, two muted lines reading Turn on backups to keep a copy of every note off this computer., a small filled button labeled Turn on backups, and the muted underlined link How backups work under it" width=440

An `EmptyContent` stacking two actions 12 px apart: a small primary button
(`ButtonSize::Sm`, 34 px tall) above a muted link-style button
(`ButtonVariant::Link`, with `text-muted-foreground` added through
`ButtonProps::classes`). `icons::Cloud` sits in the media pill above.
