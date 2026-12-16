A card is a box that keeps the things about one subject together: a shared
folder, say, with its name, a line about it and a button that opens it.
`Card` builds the box, with rounded corners, a thin border, a small shadow and
the card color, a little lighter than the page. Inside it go up to three
parts, from top to bottom:

- `CardHeader`, which holds a `CardTitle`, a `CardDescription` under it and,
  if you want one, a `CardAction` at its right, such as an Edit button.
- `CardContent`, the main part, with what the card is about.
- `CardFooter`, a row at the bottom, most often for buttons.

All seven are plain functions. Each one builds its element and returns the
node at once, so you call it yourself, with no `component` around it. Each takes
a `CardPartProps` struct (`{}` or `{.classes = "..."}`), then what
goes inside, in order: `CardTitle({}, "Shared folder")` is a title with
no extra classes. Your `classes` are added after the part's own, and where
the two set the same thing, yours win: `Card({.classes = "w-96"}, ...)`
makes the card 384 px wide, instead of as wide as the space around it. A card
keeps no state of its own: it shows for as long as your code builds it.

## CardPartProps

Props shared by `Card`, `CardHeader`, `CardTitle`, `CardDescription`,
`CardAction`, `CardContent`, and `CardFooter`. Its single `classes` field
(default empty) appends utility classes after the part's built-in styles so
yours win on conflict. Pass `{}` for defaults or `{.classes = "border-b"}` to
customize layout, borders, or width.

## Card

Builds the box of a card and returns its node. The arguments after the
`CardPartProps` struct are what goes inside, from top to bottom: most often a
`CardHeader`, a `CardContent` and a `CardFooter`. The card puts 24 px of space
between two parts, above the first and below the last, so the parts themselves
add no space above or below them, only 24 px at their left and right. The
corners are rounded by 13 px, the border is 1 px wide, and the words inside
take the color of text, which is the same on a card as on the page.

## Card.inc alt="A card with the bold title Shared folder, the line Notes that everyone on your team can read under it in a softer color, the line 12 notes, the last one changed today, and a filled button labeled Open the folder at the bottom left" width=380

A card with all three parts. The header holds the title and the line under
it. The content holds one line of words, which `txt("text-sm", ...)`
builds: `txt` takes classes and words, and `text-sm` sets the words'
size to 14 px. The footer holds a `Button`, from `ui/components/button.h`,
which is why the example includes that header. Its props, `{}`, keep every
default, so it is filled with the primary color.

A card is as wide as the space around it, and the picture gives it 380 px.

## CardHeader

Builds the top part of a card and returns its node. It lays out its children
in a grid with 8 px between them: the title and the description in one
column, in the order you give them, and a `CardAction`, if there is one, in a
second column at the right. Like every part, it has 24 px of space at its left
and right.

Give the header the class `border-b` for a line under it. The header then
also gets 24 px of space under its words, so the line sits halfway between
the header and the part under it.

## CardHeader.inc alt="A card whose header, with the bold title Reading list and the line Three books to finish this month, has a thin line under it, and under the line the words Next up: chapter 4 of the garden book" width=380

A header with the class `border-b`. There are 24 px between the description
and the line, and 24 px more between the line and the content.

## CardTitle

Builds the title of a card and returns its node: semibold words, 16 px, on a
line 16 px tall, with no space above or below them. Put it in a
`CardHeader`.

## CardTitle.inc alt="A card with the small line Words written today in a softer color, and under it the number 1,284 in large bold digits" width=380

A card that shows one number, as a dashboard does. Here the description comes
first, as a label, and the title under it holds the number: the header keeps
its children in the order you give them. `text-3xl`, added to the title's
classes, sets its size to 30 px.

## CardDescription

Builds the line under a title and returns its node: 14 px words, in a softer
color than the title. When the words are too long for one line, they wrap
onto the next. Put it in a `CardHeader`, after the title.

## CardDescription.inc alt="A card with only a header: the bold title No notes yet, and under it the line The notes you write show up here in a softer color" width=380

A card with only a header, as an app might show before there is anything to
list. With no content and no footer, the card ends 24 px under the
description.

## CardAction

Builds the place for an action in a header, such as a button that edits what
the card shows, and returns its node. Put it in a `CardHeader`. The header
then gets a second column for it, as wide as the action, at its right, and
the title and the description share the first column. The action reaches
down past both rows, and sits at their top, against the right edge.

Put it after the title and the description, as the example below does: a
screen reader reads the parts of a header in the order you give them, and the
title should come first.

## CardAction.inc alt="A card with the bold title Shopping list and the line Changed 5 minutes ago at its left, a small outline button labeled Edit at its top right, and the line Bread, milk and two lemons under them" width=380

`edit` holds the props of the Edit button, a `ButtonProps`.
`ButtonVariant::Outline` gives it a thin border, and `ButtonSize::Sm` makes it
34 px tall instead of 40. The button's top lines up with the top of the title.

## CardContent

Builds the main part of a card and returns its node. It adds only 24 px of
space at its left and right, the same as the header and the footer, so the
words of all three start at the same place. What goes inside is up to you:
lines of words, a list, a form or a chart.

## CardContent.inc alt="A card with the bold title Storage, and under it three lines: Notes: 1.2 GB, Photos: 3.4 GB and Free: 5.4 GB" width=380

The content's classes lay out its three lines: `flex flex-col` puts them in a
column, `gap-2` puts 8 px between them, and `text-sm` makes their words
14 px. The lines take that size from the content, so their own classes are
empty.

## CardFooter

Builds the bottom part of a card and returns its node: a row, with what is in
it centered from top to bottom, and 24 px of space at its left and right.

Give the footer the class `border-t` for a line above it. The footer then
also gets 24 px of space above its row, so the line sits halfway between the
footer and the part above it.

## CardFooter.inc alt="A card with the bold title Weekly summary and the line An email every Monday with what changed, then a thin line across the card, and under it two buttons at the right: an outline one labeled Not now and a filled one labeled Turn it on" width=380

A footer with the class `border-t`, for the line above it. `justify-end`
moves the buttons to the right end of the row, and `gap-2` puts 8 px between
them. The first button is `ButtonVariant::Outline`, with a thin border, and
the second keeps the default look, filled with the primary color.
