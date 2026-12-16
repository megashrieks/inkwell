Most languages are written from left to right, as English is. Some, like
Arabic and Hebrew, are written from right to left, and an app in one of
them is laid out as a mirror image of the same app in English: the words of
a dialog start at its right edge, its X is in the top left corner, and a
row of buttons starts at the right. This header tells the components of
your app which way it reads.

An app that reads from right to left sets the direction in two places:

- `->attr("dir", "rtl")` on an element turns that element and everything
  in it around. Its words and its rows start at the right edge, and the
  arrow keys follow: the Left arrow key moves to the next tab of a row of
  tabs, and raises the value of a slider.
- A `DirectionProvider` above your components gives them the direction
  too. A dialog, a popover, a menu or a tooltip draws in a layer above the
  page, which is not inside your element, so the `dir` of your element
  does not reach it. Each of these components puts the direction of the
  provider on its own layer instead.

Put the provider right around the element with `dir`, as the example under
`DirectionProviderProps` does. `use_direction` reads the direction in a
component of your own, for a choice that classes cannot make, such as the
side of a button where a popover opens.

## DirectionProviderProps

The direction that a `DirectionProvider` gives the components below it.
Its one field is `direction`, so the props of an app in Arabic are
`{.direction = Direction::Rtl}`. `Direction` is the type of a direction,
with the three values in the table:

| Field | What it does | Default |
|---|---|---|
| `direction` | `Direction::Ltr` for a language written from left to right, as English; `Direction::Rtl` for one written from right to left, as Arabic; `Direction::Auto` to let each layer find its own direction in its words | `Direction::Ltr` |

With `Direction::Auto`, each layer reads in the direction of the first
letter of its words: a menu whose first item is an Arabic word reads from
right to left, and a menu whose first item is an English word reads from
left to right. Digits, spaces and punctuation belong to neither direction,
so a tooltip that holds only 2:00 reads from left to right.

## type_DirectionProviderProps.inc alt="A dark layer over the window, with the outline button Sync under it at the top right, and over it in the middle a box that reads from right to left: a small X in its top left corner, the bold title Sync is off and the line Last synced on June 2, 2026 in gray, both against its right edge, and at its bottom left the button Turn on, with the outline button Later at its right" screen open="role=button:Sync" size=640x280 width=616

A dialog in an app that reads from right to left, opened by the button
Sync. The picture shows it open, after a click on the button. Compare it
with the dialogs of the [dialog page](dialog.md), which read from left to
right: here the X is in the top left corner of the box, the title and the
line under it start at its right edge, and the buttons are at its bottom
left, with Turn on at the far left.

`DirectionProvider({.direction = Direction::Rtl}, ...)` gives the
direction to the dialog below it. `div` builds a plain box, with its
classes first, here none, and its children after them, here the dialog.
`->attr("dir", "rtl")` sets the attribute `dir` of that box to `rtl`, so
the box reads from right to left too, and the button Sync starts at its
right end.

The rest is a dialog, built as the dialog page builds them. Every part is
called directly with its props struct and its children. `Dialog` is
the root, which keeps whether the dialog is open, `DialogTrigger` makes the
button Sync open it, and `DialogContent` is the box. The box is 512 px wide
in a window at least 640 px wide, and `.classes = "sm:max-w-sm"` makes it
384 px there instead, as in the picture. `DialogHeader` holds the title,
`DialogTitle`, over the line `DialogDescription`, and `DialogFooter` holds
the buttons. `DialogClose` makes the button Later close the dialog. `Button`
builds a button from its props and its label, and
`.variant = ButtonVariant::Outline` gives it a thin border.

The box reads from right to left because of the provider alone, since it
draws in the layer above the page, outside the box with `dir`. Without the
provider, the button Sync would still start at the right, but the dialog
would open from left to right, with its X in the top right corner.

The line under the title ends without a period, on purpose. In a part that
reads from right to left, a period after English words shows at the left
end of the line, so `"Last synced on June 2, 2026."` would show as
`.Last synced on June 2, 2026` there: the period takes the direction of
the part, and not that of the words before it. After Arabic words, the left end
is where the sentence ends, and the period shows where it belongs.

## DirectionProvider

Builds the provider and returns its node. Call it yourself with its
props and the children it holds, as
`DirectionProvider({.direction = Direction::Rtl}, child)`. It adds no
element: its children take its place, so a provider around two buttons in a
row leaves them in that row.

These components read the provider, and put its direction on what they
draw in the layer above the page:

- the box of a `Dialog`, an `AlertDialog`, a `Sheet` and a
  `CommandDialog`;
- the box of a `Popover`, a `Tooltip` and a `HoverCard`, and the calendar
  of a `DatePicker`, which opens in a popover;
- the menus of a `DropdownMenu`, a `ContextMenu` and a `Menubar`, and the
  lists of a `Select`, a `NativeSelect`, and the month and year lists of a
  `Calendar`.

Two things about placement change with it too. A submenu opens to the left
of its menu instead of the right. And a popover that opens above or below
its trigger and lines up with the start of it, with
`.align = overlay::AnchoredAlign::Start`, lines up with the right edge of
the trigger, where a line starts from right to left. The side where it
opens stays the same: `SideBottom` is still under the trigger, and
`SideRight` still on its right.

A `Toaster` does not read the provider: its toasts read from left to right
under any provider, and the `dir` of your element does not reach them
either.

When the `direction` of a provider changes, as when a person switches the
app from English to Arabic, every component below it that reads it draws
again, in the new direction.

## use_direction

Returns the direction of the nearest `DirectionProvider` above the
component that calls it: `Direction::Rtl` in the example below. Without a
provider above, it returns `Direction::Ltr`. It returns `Direction::Auto`
as it is, and not the direction that the words find, so test for the
direction you need, as in `use_direction() == Direction::Rtl`: then
`Direction::Auto` counts as left to right.

Call it in a component below the provider, as `HelpButton` in the example
is. In the function that builds the provider, such as `example`, it returns
`Direction::Ltr`, because that provider is below the function and not
above it.

Most of the time no code needs the direction, because classes follow it on
their own: `ms-2` puts 8 px of space before an element, on its left in
English and on its right in Arabic. `rtl:rotate-180` turns an icon around
only in a part that reads from right to left, as the arrow between the
steps of a breadcrumb does. `use_direction` is for a choice that classes
cannot make, such as the side of a popover, which is a prop.

When the direction of the provider changes, the component that called
`use_direction` draws again, and the call returns the new direction.

Leave out the last parameter, `site`, a `Site`: its default, `Site()`,
records the place of your call, its file, line and column. The component
keeps its link to the provider under that place from one drawing to the
next.

## use_direction.inc alt="A line that reads from right to left: the word Backups at its right edge, the outline button Help at its left, on a soft fill under the pointer, and to the left of the button a box with a thin border and the words A copy of every note is saved each night at 2:00 on two lines, against its right edge" screen open="role=button:Help" size=640x144 width=616

A help button whose popover opens after it, in the direction of the line:
to the right of the button in English, and to its left in a language
written from right to left. The picture shows the line from right to left,
after a click on Help: the word Backups at the right edge, the button Help
at its left, and the popover at the left of the button.

`HelpButton` is a component, a function that takes no arguments and returns a
node, and `component(HelpButton)` shows it in the tree. As a component, it can
call `use_direction`, which returns `Direction::Rtl` here, under the
provider of `example`. `Side` names a side, one of `SideTop`,
`SideRight`, `SideBottom` and `SideLeft`, and the first line picks
`SideLeft` or `SideRight` with `? :`, which gives the value before the
colon when the test before `?` is true, and the value after the colon when
it is not.

`Popover` keeps whether the popover is open, `PopoverTrigger` makes the
button Help open it, and `PopoverContent` is the box that opens. They take
`PopoverProps{}`, `PopoverPartProps{}` and `PopoverContentProps`, whose
fields the [popover page](popover.md) lists. `.side = side` opens the box
on the side picked above, 4 px from the button. `w-56` makes it 224 px
wide, and `text-sm` gives it 14 px letters. Its words start at its right
edge, as the box takes the direction of the provider too.

In `example`, `txt("font-medium", "Backups")` builds a line of words,
with its classes first: `font-medium` makes them a little bolder.
`flex items-center gap-2 py-10` puts the word and the button in a row,
centered on one line and 8 px apart, with 40 px of space above and below,
as the box is taller than the button. The row starts at the right, because
of its `dir`.
