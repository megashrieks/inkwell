# `ui/components/alert.h`

An alert is a box that tells a person something they should notice: that
their changes are saved, or that a file could not be saved. `Alert` builds
the box, with a colored bar 4 px wide down its left side. Inside it go an
icon, if you want one, a title in bold, which `AlertTitle` builds, and a few
lines under the title, which `AlertDescription` builds.

These three are plain functions. Each one builds its element and returns the
node at once, so you call it yourself, with no `component` around it:
`Alert({}, AlertTitle({}, "Changes saved"))` is an alert
with only a title. The arguments after each part's props struct are what goes
inside, in order. An alert keeps no state of its own: it shows for as long as
your code builds it.

```cpp
enum class AlertVariant : u8 {
  Default, Destructive, Count
};
```

The colors of an alert:

| Variant | Looks like | Use it for |
|---|---|---|
| `Default` | A soft secondary fill, with the bar and direct icon in the primary text color | News that needs nothing from the reader, like Changes saved |
| `Destructive` | A faint red-tinted fill (`bg-destructive/5`), with a red bar, red icon, and red text | Something that went wrong, like a file that could not be saved |

In a `Default` alert, the bar and direct `<svg>` icon use `--primary-text`
while the title and description keep `text-secondary-foreground`. In a
`Destructive` alert, the fill is a 5% destructive tint and the bar, icon,
title, and description all use `text-destructive`.

`Count` is not a look. It is the number of looks, 2.

Example (`type_AlertVariant.inc`):

```cpp
#include "ui/components/alert.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return alert_classes(AlertVariant::Destructive);
}
```

This example shows `AlertVariant` at work, through `alert_classes`, which is
explained further down. `alert_classes` takes a variant and returns the
classes that an alert with that look gets, as one string. Here it returns the
classes of a destructive alert: first the classes that every alert has, like
`grid` and `border-s-4`, then its colors,
`bg-destructive/5 text-destructive border-s-destructive [&>svg]:text-destructive`.
The last of those, `[&>svg]:text-destructive`, makes an icon directly inside
the alert red.

```cpp
struct AlertProps {
  AlertVariant variant = AlertVariant::Default;
  Str classes;
};
```

Everything about one alert. Name only the fields you change, as in
`{.variant = AlertVariant::Destructive}`:

| Field | What it does | Default |
|---|---|---|
| `variant` | The colors, from `AlertVariant` | `Default` |
| `classes` | Your own classes, added after the alert's. Where the two set the same thing, yours win: `"w-96"` makes the alert 384 px wide, instead of as wide as the space around it | none |

Example (`type_AlertProps.inc`):

```cpp
#include "ui/components/alert.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Alert(AlertProps{}, icon("", icons::Info),
               AlertTitle({}, "Changes saved"),
               AlertDescription({}, "Your three drafts are saved on this computer."));
}
```

An alert in the `Default` colors, with three things inside it, in order: an
icon, a title and a line under the title. `icon("", icons::Info)` builds
the icon, a letter i in a circle. `icon` takes classes, here none, and an
icon from `ui/icons.h`, which is why the example includes that header. The
`{}` in `AlertTitle` and `AlertDescription` passes an empty
`AlertPartProps`, adding no extra classes.

The icon has a column of its own, 16 px wide, with 8 px between it and the
words. The title and the line under it share the second column, so they start
at the same place. An alert is as wide as the space around it, and the
picture gives it 420 px.

```cpp
inline constexpr Str alert_classes(AlertVariant v);
```

Returns the classes of an alert with the given variant, as one string.
`Alert` calls it for you, so you need it only for an element of your own that
should look like an alert without being one, such as a hint that stays on a
form the whole time it is open.
`div(alert_classes(AlertVariant::Default), "Fields with a star are required.")`
builds that hint: `div` builds a plain box with the classes you give it,
and the words after them inside it. It looks like an alert, but a screen
reader does not treat it as one, which `Alert` explains below.

Both strings are made when your program compiles. A call only looks one up.

Example: `type_AlertVariant.inc`, above.

```cpp
template<typename... C> Node* Alert(const AlertProps& p, C&&... children);
```

Builds an alert and returns its node. After the props comes what goes
inside, in order: an icon, if you want one, then an `AlertTitle`, an
`AlertDescription`, or both. The alert is as wide as the space around it, with
sharp corners (`rounded-none`), 16 px of horizontal space and 12 px of vertical
space inside its edges (`px-4 py-3`), and 14 px words. An icon directly inside
it is 16 px, and is moved 2 px down, which centers it on the 20 px line of the
title.

The bar is on the left because English is written from left to right. Under
an element with `->attr("dir", "rtl")`, for a language written from right to
left like Arabic, the bar moves to the right side, where the words start.

A screen reader knows the node as an alert. When an alert appears in a window
that is already open, like an alert that shows after a click on Save, the
screen reader reads it out at once, even in the middle of reading something
else. It does the same when the words of a showing alert change. An alert that
is there when the window opens is read like the rest of the window. For a
static dashed-border note box (`role="note"`) with Info, Warning, Tip, and
Danger accents instead of a live alert, see [`Callout`](callout.md).

Example: `type_AlertProps.inc`, above.

```cpp
struct AlertPartProps {
  Str classes;
};
```

The props shared by `AlertTitle` and `AlertDescription`. Its single field,
`classes`, holds your utility classes (default empty), merged after the part's
built-in classes so yours win wherever both set the same property. Pass `{}`
for the default look or `{.classes = "line-clamp-none"}` to override it.

```cpp
template<typename... C> Node* AlertTitle(const AlertPartProps& p, C&&... children);
```

Builds the title of an alert and returns its node. Its first argument
is an `AlertPartProps` whose `classes` field is merged after the title's
own, and the arguments after that are its words:
`AlertTitle({}, "Changes saved")`. The title is semibold, on one line
20 px tall. A title too long for that line is cut, and ends in three dots. To
let a long title wrap onto more lines instead, pass `line-clamp-none`, as in
`AlertTitle({.classes = "line-clamp-none"}, "Your notes could not be saved to the shared folder")`.

Example (`AlertTitle.inc`):

```cpp
#include "ui/components/alert.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Alert(AlertProps{.variant = AlertVariant::Destructive}, icon("", icons::CircleAlert),
               AlertTitle({}, "The file could not be saved"));
}
```

A `Destructive` alert with only a title, The file could not be saved. The pale
tinted fill (`bg-destructive/5`), the bar, the icon (`icons::CircleAlert`), and
the title all use the theme's destructive color. With one line inside it, the
alert is 44 px tall: the 20 px line, with 12 px of space above and below it.

```cpp
template<typename... C> Node* AlertDescription(const AlertPartProps& p, C&&... children);
```

Builds the part under the title and returns its node. Like `AlertTitle`, it
takes an `AlertPartProps` first and then what goes inside: words, or elements
such as paragraphs. Each child gets a row of its own, with 8 px between rows, and the
lines of text are 20 px tall. A child is only as wide as it needs to be, so a
`Button` in the description keeps its own width instead of stretching across
the alert.

Example (`AlertDescription.inc`):

```cpp
#include "ui/components/alert.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Alert(AlertProps{}, AlertTitle({}, "Before you share"),
               AlertDescription({}, el(Tag::P, "", "Anyone with the link can read your notes."),
                                el(Tag::P, "", "You can stop sharing at any time.")));
}
```

An alert with no icon, so the title and the lines start 16 px from the bar (`px-4`).
The description holds two paragraphs, each built with
`el(Tag::P, "", ...)`. `el` builds an element of the tag you name, here
`Tag::P` for a paragraph, then takes its classes, here none, and what goes
inside it. The description puts 8 px between the two paragraphs.
