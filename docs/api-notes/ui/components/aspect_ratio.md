An aspect ratio is the shape of a box: its width divided by its height. A
video is 16:9, 16 wide for every 9 tall, and a square is 1:1. `AspectRatio`
builds a box that keeps the shape you give it. The box is as wide as the space
around it, and its height follows from its width: a 16:9 box 320 px wide is
180 px tall, and when the window grows and the box becomes 640 px wide, it is
360 px tall. Pictures and videos need this, because they look wrong when they
are stretched.

## AspectRatioProps

Configuration for one `AspectRatio` frame. Name only the fields you change, as
in `{.ratio = 16.f / 9.f}`:

| Field | What it does | Default |
|---|---|---|
| `ratio` | Width divided by height as a float (`16.f / 9.f` for 16:9, `4.f / 3.f` for 4:3). Write `.f` so division does not truncate to an integer; values of `0` or less clamp to a 1:1 square | `1` (square) |
| `classes` | Extra utility classes merged after the frame's built-in layout classes (`relative w-full overflow-hidden`) | none |

## AspectRatio

Builds the box and returns its node. Call it directly with an
`AspectRatioProps` struct and the content nodes to place inside:
`AspectRatio({.ratio = 16.f / 9.f}, child)`. The frame spans its parent's
width and derives its height from `p.ratio` (or `1` when `p.ratio <= 0`).

After the props comes what goes inside the box. To fill the box, give the
child the class `size-full`, which makes it as wide and as tall as the box, as
the example does. The box cuts off whatever is bigger than it: a child 360 px
tall in a box 180 px tall shows only its top 180 px.

## AspectRatio.inc alt="A box with rounded corners and a soft fill, 16 wide for every 9 tall, with the text 16:9 in its middle" width=320

A 16:9 box with one child. `div` builds a plain box, with its classes
first and what goes inside it after them, here the text 16:9. `size-full`
makes the child fill the box, `bg-muted` gives it a soft color, and
`rounded-md` rounds its corners. `flex items-center justify-center` puts the
text in the middle. The picture gives the box 320 px, so it is 180 px tall.
