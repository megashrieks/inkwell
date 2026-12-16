A button group joins a few buttons that belong together into one bar, like
the Archive, Report and Snooze buttons above an email, or the plus and minus
buttons of a zoom control. `ButtonGroup` builds the bar: the buttons in it
touch, the corners where two of them meet are square, and only the ends of
the bar are rounded. With `outline` as
`ButtonProps{.variant = ButtonVariant::Outline}`,
`ButtonGroup({}, Button(outline, "Day"), Button(outline, "Week"))`
is a bar of two outline buttons, Day and Week, side by side. They are
ordinary buttons, which `Button` from `ui/components/button.h` builds, and
this header includes that one for you.

A group can also hold a label that is not a button, which `ButtonGroupText`
builds, a text field, and a line between two buttons, which
`ButtonGroupSeparator` builds. Each of these functions builds its element and
returns the node at once.

## ButtonGroupProps

Everything about one group. Name only the fields you change, as in
`{.orientation = Orientation::Vertical}`:

| Field | What it does | Default |
|---|---|---|
| `orientation` | Direction from `Orientation` (defined in `ui/components/common.h`, included automatically): `Horizontal` (or `Unset`) puts buttons side by side; `Vertical` stacks them one above the other | `Orientation::Horizontal` |
| `classes` | Your own classes, added after the group's. Where the two set the same thing, yours win: `"w-72"` makes the group 288 px wide, instead of as wide as its buttons | none |

## type_ButtonGroupProps.inc alt="Two button groups: a row of three outline buttons that touch, Archive, Report and Snooze, and next to it a column of two square outline buttons, a plus sign above a minus sign"

Two groups side by side, one in each direction. `outline` and `square` are
props made once and given to several buttons. `square` also has
`.size = ButtonSize::Icon`, which makes a button a 40 px square. In the first
group, Archive, Report and Snooze touch, with one border line between two of
them, and only the outer corners of the bar are rounded, by 4 px. In the
second, `Orientation::Vertical` puts the zoom buttons one above the other, and
rounds only the top corners of the first and the bottom corners of the last. A
button that shows only an icon has no words for a screen reader to say, so
each one gets a label, as in `->aria("label", "Zoom in")`.
`icon("", icons::Plus)` draws the plus sign, 16 px wide. `icon` takes
classes, here none, and an icon from `ui/icons.h`, which is why the example
includes that header.

`div("flex items-start gap-6", ...)` puts the two groups side by side:
`div` builds a plain box, with its classes first and its children after
them. `flex` lines the children up from left to right, `items-start` lines
up their tops, and `gap-6` leaves 24 px between them.

## button_group_orientation

Returns the direction as a word, `"vertical"` for `Orientation::Vertical` and
`"horizontal"` for `Orientation::Horizontal` or `Orientation::Unset`.
`ButtonGroup` gives its node that word as `data-orientation`, so a class can
depend on the direction: `data-[orientation=vertical]:p-1`, in the classes
of a group, puts 4 px of space around the buttons of a vertical group and
none around a horizontal one. You need this function only for an element of
your own that should carry the same mark.

## button_group_orientation.inc

This example returns `"horizontal"`, the word for `Orientation::Horizontal`
(and `Orientation::Unset`). With `Orientation::Vertical`, it returns
`"vertical"`. `ButtonGroup` makes the same call for its own node, so a group
and an element of your own that calls it carry the same word.

## button_group_classes

Returns the classes of a group with the given `Orientation` (`Vertical` or
horizontal for `Horizontal`/`Unset`), as one string. `ButtonGroup` calls it
for you, so you need it only for an element of your own that should join its
children the same way, like a `Tag::Nav` of links that look like buttons:
`el(Tag::Nav, button_group_classes(Orientation::Horizontal), ...)`,
where each link has the classes
`button_classes(ButtonVariant::Outline, ButtonSize::Default)`. `el`
builds an element of the tag you name, with the classes after it and then
what goes inside.

Both strings are made when your program compiles. A call only looks one up.

## button_group_classes.inc

Calls `button_group_classes(Orientation::Vertical)` to fetch the compile-time
utility class string for a vertical group: shared layout classes (`flex`,
`w-fit`, `items-stretch`) followed by `flex-col` and the child border/radius
rules that square off touching top and bottom edges while preserving rounded
outer ends.

## ButtonGroup

Builds a group and returns its node. After the props come its children, in
order: buttons, and any labels, text fields and separators. The group is as
wide as its children, and in a horizontal group each child is as tall as the
tallest one. A screen reader knows the node as a group.

While a child has the keyboard focus, it is drawn above its neighbors, so its
focus ring shows whole instead of half under the next button. A text field
in a group, such as the one that `Input` builds, takes all the width that the
other children leave. A group can hold other groups, and then it leaves 8 px
between them instead of joining them.

## ButtonGroupPartProps

Props for `ButtonGroupText`. Its single `classes` field (default empty)
appends utility classes after the label's built-in border, fill, padding, and
typography classes so yours win on conflict. Pass `{}` for defaults or
`{.classes = "..."}` to override sizing or colors.

## ButtonGroupText

Builds a label for a group, a part of it that is not a button, like
`https://` in front of a field for a web address, and returns its node. Its
first argument is a `ButtonGroupPartProps` struct, and after it
come its words, or an icon and words. It has a border, a soft fill, 16 px of
space on each side, and 14 px words in medium weight. An icon inside it is
16 px, unless the icon has a size class of its own.

## ButtonGroupText.inc alt="A bar 288 px wide: a gray box with the words https://, joined to a text field that shows the gray hint example.com"

A field for a web address, with `https://` fixed in front of it. `Input`,
from `ui/components/input.h`, which the example includes, builds the text
field, and `{.placeholder = "example.com"}` is the hint it shows in gray
while it is empty. The group is 288 px wide because of
`{.classes = "w-72"}`, and the field takes all of that width which the label
leaves. The field has no words of its own for a screen reader to say, so it
gets the label Website, with `->aria("label", "Website")`.

## ButtonGroupSeparatorProps

Configuration for `ButtonGroupSeparator`:

| Field | What it does | Default |
|---|---|---|
| `orientation` | Line direction: `Orientation::Vertical` (or `Orientation::Unset`) stands upright for a horizontal group; `Orientation::Horizontal` lies flat for a vertical group | `Orientation::Vertical` |
| `classes` | Extra utility classes merged after the separator's built-in classes (`relative m-0! self-stretch bg-input data-[orientation=vertical]:h-auto`) | none |

## ButtonGroupSeparator

Builds a line between two buttons of a group, and returns its node. Buttons
with a border, like `Outline` ones, need none, because their borders already
draw a line where they meet. Buttons without one, like `Secondary` ones,
touch with nothing between them, and the separator gives them a 1 px line.
Pass a `ButtonGroupSeparatorProps` (defaulting to `{}`): the line stands up
for a horizontal group, or lies flat with
`ButtonGroupSeparator({.orientation = Orientation::Horizontal})` for a
vertical group. A screen reader skips the line.

## ButtonGroupSeparator.inc alt="Two small buttons with a soft fill, Copy and Paste, joined into one bar with a thin line between them"

Two `Secondary` buttons in a group, with a separator between them. `soft` is
the props of both: the `Secondary` look and the `Sm` size, 34 px tall.
Without the separator, the two fills would meet with nothing to show where
Copy ends and Paste begins.
