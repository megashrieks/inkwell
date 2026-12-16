Two indicators for work that has not finished yet: `Spinner` draws a rotating
ring icon while an action or fetch is running, and `Skeleton` draws a soft
pulsing rectangle in the shape of content that has not arrived yet.

Both are plain builder functions: call them directly without `component`, passing
an optional `SpinnerProps` or `SkeletonProps` struct (defaulting to
`{}`). Your `classes` are added after each builder's own and override anything
both set. Neither keeps state of its own: show it while work is pending and
replace it with the finished view once data is ready.

Both run infinite keyframe animations from `ui/anim.h` that stop asking for
frames while the element is scrolled out of view or clipped away, and resume
when it is painted again. Under the operating system's reduced-motion setting,
infinite progress animations keep running so the user can still tell work is
under way; pass `"motion-reduce:animate-none"` if you want a still graphic
instead.

## SpinnerProps

Configuration for `Spinner`. Its single `classes` field (default empty) merges
utility classes after the spinner's default `size-4 animate-spin` classes so
yours win on conflict. Pass `{}` for a 16 px ring matching current text color,
or `{.classes = "size-6 text-primary"}` to override size or tint.

## Spinner

Builds a spinning `icons::Loader2` ring (`ui/icons.h`) and returns its node:
16 px square (`size-4`), turning 360 degrees every second at a steady linear
speed (`animate-spin`, 1000 ms infinite). It inherits its stroke color from
the text color around it, so dropping `Spinner()` into a button or muted
status line matches that text automatically. Pass a `size-*` or `text-*` class
in `SpinnerProps::classes` to change its size or color.

`Spinner` sets `role="status"` and `aria-label="Loading"` so assistive tools
announce it as a live status indicator. Chain `->aria("label", ...)` on the
returned node to replace `"Loading"` with a more specific message (such as
`"Loading notes"`), or chain `->aria("hidden", "true")` when text right beside
the spinner already states what is happening.

## Spinner.inc alt="Three loading states in a row: a disabled muted button reading Saving... with a small ring icon to its left, a muted status label reading Syncing with a small ring icon to its left, and a larger standalone tinted ring icon on the right"

Three ways to size and place `Spinner` in a row (`div("flex items-center gap-6", ...)`):
first inside a disabled outline `Button` from `ui/components/button.h` (taking
the button's muted text color), second beside muted text (`"Syncing"`), and
third on its own at 24 px (`size-6`) in the primary accent color (`text-primary`)
with its accessible label replaced via `->aria("label", "Loading notes")`. The
picture freezes one frame of the 1-second spin.

## SkeletonProps

Configuration for `Skeleton`. Its single `classes` field (default empty)
supplies the placeholder's size and shape utilities (such as `"h-4 w-[250px]"`
or `"size-12 rounded-full"`), merged after the built-in `bg-accent
animate-pulse rounded-md` classes. Because a skeleton has no intrinsic size,
pass explicit width and height utilities whenever it should be visible.

## Skeleton

Builds a pulsing placeholder `div` and returns its node: soft accent fill
(`bg-accent`), 7 px rounded corners (`rounded-md`), `data-slot="skeleton"`,
and `animate-pulse` (fading opacity down to 0.5 and back over a 2-second
cycle).

A `Skeleton` has no width or height of its own: calling `Skeleton()` with
default empty `SkeletonProps` lays out at 0 by 0 pixels and shows nothing.
Always pass size classes in `SkeletonProps::classes` to match the shape of the
content you are waiting for, such as `"h-4 w-40"` for a heading line or
`"size-10 rounded-full"` for a round avatar; passing another `rounded-*` class
replaces the default 7 px corners.

## Skeleton.inc alt="A rounded bordered card holding placeholder shapes: a circle on the top left beside two horizontal bars of different widths, and a wider rectangular bar underneath"

A loading card placeholder (`w-72`, 288 px wide, with 13 px rounded corners
and 16 px padding) built from four `Skeleton` blocks: a 40 px circle
(`size-10 shrink-0 rounded-full`) beside a 160 px title bar (`h-4 w-40`) and
a 112 px subtitle bar (`h-3.5 w-28`), over a 64 px tall full-width content
block (`h-16 w-full`). The picture freezes one frame of the 2-second pulse.
