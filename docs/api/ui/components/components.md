# `ui/components/components.h`

`ui/components/components.h` declares nothing of its own: it includes the
headers of the components. So one line at the top of a file,
`#include "ui/components/components.h"`, gives that file every component on
these pages, such as `Button`, `Card`, `Dialog` and `Calendar`, without a line
for each header. The [catalog](../../../guide/reference.md) lists them header
by header.

```cpp
#include "ui/components/components.h"
```

The line to write. It brings every header of `ui/components` but one: charts
are opt-in, so a file that draws a chart includes `ui/layout.h` and then
`ui/components/charts.h` itself, as the [charts page](charts.md) explains.

What it costs is the time your compiler takes to read it. A file that includes
only `ui/components/button.h` makes the compiler read 18 headers of the
library, and a file that includes `components.h` makes it read 117. Apps that
use many components, such as the gallery and the files app of this
repository, include it once in a header that all their files share. A file
that uses one or two components can include just their headers, as the
examples on the other pages do: the first example of `card.h` includes
`card.h` and `button.h`. Both ways give the same components, and the second
makes the compiler read less.

Example (`all_components.inc`):

```cpp
#include "ui/components/components.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

// One include, five headers: card.h, badge.h, label.h, input.h and button.h.
Node* example() {
  return Card({.classes = "w-80"},
              CardHeader({}, CardTitle({}, "New note"),
                         CardAction({}, Badge({.variant = BadgeVariant::Secondary}, "Draft"))),
              CardContent({.classes = "grid gap-2"},
                          Label({.for_id = "note-title"}, "Title"),
                          Input({.placeholder = "Shopping list", .id = "note-title"})),
              CardFooter({.classes = "justify-end"}, Button({}, "Save")));
}
```

A card for a new note, made of the components of five headers, all from the
one include line. The components live in the namespace `iw::ui::components`,
and the `using namespace` lines at the top let the example write `Card` in
place of `iw::ui::components::Card`.

- `Card`, from `card.h`, builds the box. Its second argument is a
  `CardPartProps` holding extra classes, here `{.classes = "w-80"}`, which
  makes it 320 px wide, and the rest are its parts, from top to bottom, 24 px
  apart.
- `CardHeader` holds `CardTitle`, the semibold line New note, and
  `CardAction`, which puts its child at the top right of the header: a
  `Badge`, from `badge.h`, a small label that reads Draft.
  `BadgeVariant::Secondary` gives it a soft gray fill.
- `CardContent` holds a `Label`, from `label.h`, over an `Input`, from
  `input.h`, 8 px apart (`grid gap-2`). `Input` is a text field of one line,
  and `.placeholder` is the gray hint it shows while it is empty, here
  Shopping list. `Label({.for_id = "note-title"}, "Title")` names the
  control whose id is note-title, the field with `.id = "note-title"`: a
  click on the word Title puts the keyboard focus in the field, and a screen
  reader says Title as the name of the field.
- `CardFooter` puts its children in a row, and `justify-end` moves them to
  its right end: here one `Button`, from `button.h`, a filled button labeled
  Save. Its `{}` keeps every prop of the button at its default.
