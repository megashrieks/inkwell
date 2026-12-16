# `ui/components/kbd.h`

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

```cpp
struct KbdPartProps {
  Str classes;
};
```

Props shared by `Kbd` and `KbdGroup`. Its single `classes` field (default
empty) appends utility classes after the part's built-in keycap or chord
layout classes so yours win on conflict. Pass `{}` for defaults or
`{.classes = "..."}` to override spacing, width, or text size.

```cpp
template<typename... C> Node* Kbd(const KbdPartProps& p, C&&... children);
```

Single keycap (`<kbd data-slot="kbd">`, `inline-flex h-6 w-fit min-w-6
items-center justify-center gap-1 rounded-[3px] border border-b-[3px]
border-muted-foreground bg-background px-1.5 font-mono text-xs font-semibold
text-foreground select-none pointer-events-none`). Single-character legends
hold a 24x24 px square footprint (`min-w-6 h-6`), child SVGs without an
explicit `size-*` class automatically size to 12 px (`size-3`), and
`pointer-events-none` lets clicks pass through to a wrapping `Button`.
Inside any `data-slot="tooltip-content"` container, border, fill, and text
invert to `border-background`, `bg-foreground`, and `text-background`.

Example (`Kbd.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/kbd.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div(
      "flex flex-col items-start gap-3",
      div("flex flex-wrap items-center gap-2",
             Kbd({}, "J"),
             Kbd({}, "Home"),
             Kbd({}, icon("", icons::Search)),
             Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm},
                    "Search", Kbd({}, "/"))),
      div("inline-flex items-center gap-2 rounded-md bg-foreground px-3 py-1.5 text-xs text-background",
             txt("", "Inside tooltip-content"),
             Kbd({}, "F1"))
          ->data("slot", "tooltip-content"));
}
```

Shows four standard `Kbd` placements in the top row (single-letter `"J"`,
wider `"Home"`, 12 px `icons::Search`, and `"/"` inside a small outline
`Button`) above a `data-slot="tooltip-content"` container demonstrating
automatic inverted keycap colors on `"F1"`.

```cpp
template<typename... C> Node* KbdGroup(const KbdPartProps& p, C&&... children);
```

Inline chord container (`<kbd data-slot="kbd-group">`, `inline-flex
items-center gap-1.5`) that emits a wrapping `Tag::Kbd` element around child
`Kbd` caps and optional separator nodes (such as `+` or `/` spans). Unlike
`Kbd`, `KbdGroup` adds no border or background of its own, only consistent
6 px spacing and vertical centering between caps.

Example (`KbdGroup.inc`):

```cpp
#include "ui/components/kbd.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div(
      "flex flex-col gap-2.5",
      div("flex items-center justify-between gap-4",
             txt("text-sm", "Command palette"),
             KbdGroup({}, Kbd({}, "Ctrl"),
                      el(Tag::Span, "text-xs text-muted-foreground", "+"),
                      Kbd({}, "K"))),
      div("flex items-center justify-between gap-4",
             txt("text-sm", "Toggle bold"),
             KbdGroup({}, Kbd({}, "Ctrl"),
                      el(Tag::Span, "text-xs text-muted-foreground", "+"),
                      Kbd({}, "B"))),
      div("flex items-center justify-between gap-4",
             txt("text-sm", "Find next"),
             KbdGroup({}, Kbd({}, "Shift"), Kbd({}, "F3"))));
}
```

Stacks three shortcut rows using `KbdGroup` to hold multi-key chords: the
first two separate `Kbd` caps with a muted `"+"` `Tag::Span` (`el`), while
the third places `"Shift"` and `"F3"` directly in `KbdGroup` with its default
6 px gap.
