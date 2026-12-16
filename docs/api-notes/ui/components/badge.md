A badge is a small label that marks something: Draft next to a document, New
next to a feature, Failed next to a test. `Badge` builds one: a few words in
12 px semibold letters, in a box at least 24 px tall, with corners rounded by
3 px. `Badge(BadgeProps{}, "Draft")` is a badge that says Draft. It is a
label, not a button, so a click on it does nothing, unless you make it a link,
as `BadgeProps` explains.

Call `Badge` yourself, with no `component` around it: it builds its element and
returns the node at once, and keeps no state.

## BadgeVariant

The colors of a badge:

| Variant | Looks like | Use it for |
|---|---|---|
| `Default` | A fill in the color of text, with its words in the color of the page | A stage, like Draft or Released |
| `Secondary` | A soft fill | A stage that needs less notice, like Archived |
| `Destructive` | A soft fill, with a red bar 4 px wide on its left | Something stopped or on hold, like Failed |
| `Outline` | A thin border in the color of text, on the page color | A label next to filled ones that should not compete with them, like Beta |
| `Ghost` | Only its words, in a softer color | The least important label, like a date |
| `Link` | Its words, underlined | A label that opens its details, as a link |

`Count` is not a look. It is the number of looks, 6.

## type_BadgeVariant.inc

This example shows `BadgeVariant` at work, through `badge_classes`, which is
explained further down. `badge_classes` takes a variant and returns the
classes that a badge with that look gets, as one string. Here it returns the
classes of a secondary badge: first the classes that every badge has, like
`inline-flex` and `text-xs`, then its colors, `bg-muted text-foreground`, and
last `[a&]:hover:underline`, which underlines a badge that is a link while
the pointer is over it.

## BadgeProps

Everything about one badge. Name only the fields you change, as in
`{.variant = BadgeVariant::Outline}`:

| Field | What it does | Default |
|---|---|---|
| `variant` | The colors, from `BadgeVariant` | `Default` |
| `classes` | Your own classes, added after the badge's. Where the two set the same thing, yours win: `"px-3"` gives 12 px of space on each side of the words instead of 8 px | none |
| `as` | The element to build. `Tag::A` makes the badge a link: add its address with `->attr("href", url)` | `Tag::Span` |

A badge that is a link changes while the pointer is over it: `Default`,
`Secondary` and `Destructive` badges underline their words, `Ghost` badges
also turn to the color of text, and `Outline` and `Link` badges get a soft
fill. While it has the keyboard focus, it gets a 2 px ring in the color of
text, 1 px outside its edge.

## type_BadgeProps.inc alt="Six badges in a row, one of each variant, each labeled with its name: Default, filled in the color of text; Secondary, with a soft fill; Destructive, with a soft fill and a red bar on its left; Outline, with a thin border; Ghost, words only; and Link, underlined words"

One badge of each variant, in a row, each labeled with its name.
`div("flex items-center gap-2", ...)` puts them in that row: `div`
builds a plain box, with its classes first and its children after them.
`flex` lines the children up from left to right, `items-center` centers them
from top to bottom, and `gap-2` leaves 8 px between them. Each badge is only
as wide as its words, plus 8 px on each side.

## badge_classes

Returns the classes of a badge with the given variant, as one string. `Badge`
calls it for you, so you need it only for an element of your own that should
look like a badge, such as a count inside a tab:
`el(Tag::Span, badge_classes(BadgeVariant::Secondary), "12")`. `el`
builds an element of the tag you name, here `Tag::Span`, with the classes
after it and then what goes inside.

All 6 strings are made when your program compiles. A call only looks one up.

## Badge

Builds a badge and returns its node. After the props come its contents, in
order: words, an icon, or both. An icon inside is 12 px, with 6 px between it
and the words. The pointer does not stop at the icon, so on a badge that is a
link, a click on the icon is a click on the link. The words stay on one line,
however narrow the space around the badge.

`->aria("invalid", "true")` on the node that `Badge` returns adds a 1 px red
border, for a badge that marks something wrong, like an address that is not
an email address in a list of recipients.
