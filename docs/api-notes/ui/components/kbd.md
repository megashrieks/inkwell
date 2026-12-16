Keycap badges and shortcut chords built on `<kbd>` (`Tag::Kbd`). `Kbd` draws
a single keycap with a monospaced legend, a 1 px rim (`border-muted-foreground`),
and a heavier 3 px bottom lip (`border-b-[3px]`) that gives each cap physical
key depth; `KbdGroup` arranges a sequence of keycaps and optional separators
on a shared inline flex baseline.

Both builders return a mutable `Node*`, take a `KbdPartProps` struct (`{}` or
`{.classes = "..."}`) whose `classes` merge last, and accept arbitrary children
(text legends, `icon` symbols, or separator spans via `el`). Inside an
ancestor carrying `data-slot="tooltip-content"` (such as `TooltipContent`
from `ui/components/tooltip.h`), `Kbd` automatically inverts its border,
background, and foreground tokens so keycaps remain legible on dark tooltip
surfaces. Examples below pair `Kbd` with `Button` (`ButtonVariant`,
`ButtonSize`), `div`, `txt`, `icon`, and `el`.

## KbdPartProps

Props shared by `Kbd` and `KbdGroup`. Its single `classes` field (default
empty) appends utility classes after the part's built-in keycap or chord
layout classes so yours win on conflict. Pass `{}` for defaults or
`{.classes = "..."}` to override spacing, width, or text size.

## Kbd

Single keycap (`<kbd data-slot="kbd">`, `inline-flex h-6 w-fit min-w-6
items-center justify-center gap-1 rounded-[3px] border border-b-[3px]
border-muted-foreground bg-background px-1.5 font-mono text-xs font-semibold
text-foreground select-none pointer-events-none`). Single-character legends
hold a 24x24 px square footprint (`min-w-6 h-6`), child SVGs without an
explicit `size-*` class automatically size to 12 px (`size-3`), and
`pointer-events-none` lets clicks pass through to a wrapping `Button`.
Inside any `data-slot="tooltip-content"` container, border, fill, and text
invert to `border-background`, `bg-foreground`, and `text-background`.

## Kbd.inc alt="Two rows of keycaps: the top row shows a square J cap, a wider Home cap, a search-icon cap, and a small outline Search button containing a slash cap; the bottom row shows an inverted tooltip-content pill labeled Inside tooltip-content with an inverted F1 keycap" width=360

Shows four standard `Kbd` placements in the top row (single-letter `"J"`,
wider `"Home"`, 12 px `icons::Search`, and `"/"` inside a small outline
`Button`) above a `data-slot="tooltip-content"` container demonstrating
automatic inverted keycap colors on `"F1"`.

## KbdGroup

Inline chord container (`<kbd data-slot="kbd-group">`, `inline-flex
items-center gap-1.5`) that emits a wrapping `Tag::Kbd` element around child
`Kbd` caps and optional separator nodes (such as `+` or `/` spans). Unlike
`Kbd`, `KbdGroup` adds no border or background of its own, only consistent
6 px spacing and vertical centering between caps.

## KbdGroup.inc alt="Three shortcut rows stacked vertically: Command palette with Ctrl + K, Toggle bold with Ctrl + B, and Find next with Shift F3 spaced without a plus sign" width=320

Stacks three shortcut rows using `KbdGroup` to hold multi-key chords: the
first two separate `Kbd` caps with a muted `"+"` `Tag::Span` (`el`), while
the third places `"Shift"` and `"F3"` directly in `KbdGroup` with its default
6 px gap.
