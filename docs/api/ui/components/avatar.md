# `ui/components/avatar.h`

An avatar is the small picture that stands for a person, next to their name
or their messages. `Avatar` builds one: a square with rounded corners that
shows the person's photo. Before the photo has loaded, and when there is no
photo, it shows a fallback instead, most often the person's initials, like SK
for Sam Kim. `AvatarFallback` builds the fallback, and `AvatarBadge` a small
mark for a corner of the avatar. `AvatarGroup` overlaps a few avatars in a
row, and `AvatarGroupCount` ends that row with the number of people it leaves
out, like +3.

Call `Avatar` directly, as in
`Avatar({.fallback = AvatarFallback({}, "SK")})`. It copies the path
and the name of the photo before it returns, so they may come from a `String`
that your function is about to throw away. Passing `Avatar` to `component` is a
compile error so this mistake cannot happen by accident.

```cpp
enum class AvatarSize : u8 {
  Sm, Default, Lg
};
```

The size of an avatar. The words of a fallback grow with it:

| Size | Square | Words |
|---|---|---|
| `Sm` | 24 px | 12 px |
| `Default` | 32 px | 14 px |
| `Lg` | 40 px | 16 px |

Example (`type_AvatarSize.inc`):

```cpp
#include "ui/components/avatar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

constexpr auto example = AvatarSize::Sm;
```

This example names a size, `AvatarSize::Sm`. Put it in the props, as
in `Avatar({.size = AvatarSize::Sm, .fallback = AvatarFallback({}, "SK")})`,
for a 24 px avatar. The example `Avatar.inc` further down shows all three
sizes.

```cpp
struct AvatarImage {
  Str src, alt;
};
```

The photo of an avatar, in two strings. `src` is where the photo comes from:
the path of a PNG or JPEG file, like `"C:/photos/sam.jpg"`, or the name of an
image in memory, as the [images page](../images.md) explains. `alt` is what a
screen reader says for the photo, most often the person's name. An empty `src`
means no photo, and the avatar shows its fallback.

Example (`type_AvatarImage.inc`):

```cpp
#include "ui/components/avatar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

AvatarImage example() { return {.src = "sam.png", .alt = "Sam Kim"}; }
```

An `AvatarImage` for the file `sam.png`, which a screen reader calls Sam Kim.
An avatar takes it as the `image` field of its props:
`Avatar({.image = {.src = "sam.png", .alt = "Sam Kim"}})`.

```cpp
struct AvatarProps {
  AvatarImage image;
  AvatarSize size = AvatarSize::Default;
  u32 fallback_delay_ms = 0;
  const Node* fallback = nullptr;
};
```

Everything about one avatar. Name only the fields you change:

| Field | What it does | Default |
|---|---|---|
| `image` | The photo, as an `AvatarImage` | none, so the fallback shows |
| `size` | The size, from `AvatarSize` | `Default`, 32 px |
| `fallback_delay_ms` | How long the fallback waits, in milliseconds, while the photo loads: `300` waits 0.3 seconds. A photo that is missing or cannot load shows the fallback at once | `0`, no wait |
| `fallback` | What shows when the photo does not, built with `AvatarFallback` | none, so the square is empty |

With no wait, the initials show while the photo loads, and then the photo
takes their place, which can look like a flash. With
`.fallback_delay_ms = 300`, the square stays empty for the first 0.3 seconds
instead, so a photo that loads within that time appears with no initials
before it.

Example (`type_AvatarProps.inc`):

```cpp
#include "ui/components/avatar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Avatar(AvatarProps{.image = {"sam.png", "Sam Kim"},
                                .size = AvatarSize::Lg,
                                .fallback = AvatarFallback({}, "SK")});
}
```

A large avatar for Sam Kim. There is no file `sam.png`, so the photo cannot
load, and the avatar shows its fallback, the initials SK, at once. With the
file in place, the photo would take the place of the initials as soon as it
loads.

```cpp
struct AvatarPartProps {
  Str classes;
};
```

Props shared by `AvatarFallback`, `AvatarBadge`, `AvatarGroup`, and
`AvatarGroupCount`. Its single `classes` field (default empty) appends utility
classes after the part's built-in styles so yours win where both set the same
property. Pass `{}` for the default styling or `{.classes = "..."}` to customize
colors, spacing, or size.

```cpp
template<typename... C> Node* AvatarFallback(const AvatarPartProps& p, C&&... content);
```

Builds the fallback and returns its node. After an `AvatarPartProps`
come the content children it shows: initials, as in
`AvatarFallback({}, "SK")`, or an icon. It fills the square, with its
words in semibold in the middle, on a soft violet. Give it to the avatar in
the props, as `.fallback`, and not after them, where it would show even over a
photo that has loaded.

Example (`AvatarFallback.inc`):

```cpp
#include "ui/components/avatar.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Avatar({.fallback = AvatarFallback({}, icon("size-4", icons::User))});
}
```

A fallback that shows an icon instead of initials, for a person whose name
you do not know. `icon("size-4", icons::User)` builds the icon: `icon`
takes classes, here `size-4` for 16 px, and an icon from `ui/icons.h`, here
`User`, the outline of a person. The avatar has the default size, 32 px, and
no photo at all, so it shows the fallback.

```cpp
template<typename... C> Node* AvatarBadge(const AvatarPartProps& p, C&&... content);
```

Builds a small mark for the corner of an avatar and returns its node: a 10 px
violet square at the bottom right, with a 2 px ring in the color of the page
around it, which keeps it apart from the photo. After an
`AvatarPartProps`, pass what it shows, most often an icon, which it makes
8 px. Pass it to `Avatar` after the props, as the next example does.

Example (`AvatarBadge.inc`):

```cpp
#include "ui/components/avatar.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Avatar({.size = AvatarSize::Lg, .fallback = AvatarFallback({}, "SK")},
                AvatarBadge({}, icon("", icons::Check)));
}
```

A large avatar with a badge that holds a check mark, `icons::Check`. What
comes after the props of `Avatar` is drawn inside the avatar, after the photo
and the fallback, so the badge is on top of both.

```cpp
template<typename... C> Node* Avatar(AvatarProps props, C&&... children);
```

Builds the avatar and returns its node. After the props come its children,
which are drawn over the photo, most often one `AvatarBadge`. The avatar
shows the photo once it has loaded, and the fallback before that, or when
there is no photo or it cannot load. A photo that is not square is cut to fill
the square: of a photo twice as wide as it is tall, the middle half shows.

A screen reader says the `alt` of the photo once the photo has loaded, and
until then reads the fallback, like SK.

Example (`Avatar.inc`):

```cpp
#include "ui/components/avatar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return div("flex items-center gap-2",
                Avatar({.size = AvatarSize::Sm, .fallback = AvatarFallback({}, "SK")}),
                Avatar({.fallback = AvatarFallback({}, "SK")}),
                Avatar({.size = AvatarSize::Lg, .fallback = AvatarFallback({}, "SK")}));
}
```

The three sizes side by side, each with the fallback SK: `Sm`, `Default`
and `Lg`. `div("flex items-center gap-2", ...)` puts them in a row.
`div` builds a plain box, with its classes first and its children after
them: `flex` lines the children up from left to right, `items-center` centers
them from top to bottom, and `gap-2` leaves 8 px between them.

The props are written as `{...}` here, with no `AvatarProps` in front: C++
knows the type from `Avatar`.

```cpp
template<typename... C> Node* AvatarGroup(const AvatarPartProps& p, C&&... members);
```

Builds a row of avatars that overlap, and returns its node. After an
`AvatarPartProps` come the avatars, in order. Each one covers the last 8 px of
the one before it, and each gets a 1 px ring in the color of the page, which
draws a thin line between them where they overlap. A screen reader hears the
row as one group.

Example (`AvatarGroup.inc`):

```cpp
#include "ui/components/avatar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return AvatarGroup({}, Avatar({.fallback = AvatarFallback({}, "SK")}),
                     Avatar({.fallback = AvatarFallback({}, "AL")}),
                     Avatar({.fallback = AvatarFallback({}, "JM")}));
}
```

Three people in one row, SK, AL and JM, each 32 px. Each avatar covers 8 px
of the one before it, so the row is 80 px wide instead of 96 px.

```cpp
template<typename... C> Node* AvatarGroupCount(const AvatarPartProps& p, C&&... content);
```

Builds the count at the end of a row and returns its node: a 32 px square,
the size of a `Default` avatar, with the count in 14 px semibold words on a
soft violet. After an `AvatarPartProps`, pass what it shows: words,
like `"+3"`, or an icon, which it makes 16 px.

Example (`AvatarGroupCount.inc`):

```cpp
#include "ui/components/avatar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return AvatarGroup({}, Avatar({.fallback = AvatarFallback({}, "SK")}),
                     Avatar({.fallback = AvatarFallback({}, "AL")}),
                     AvatarGroupCount({}, "+3")->aria("label", "3 more people"));
}
```

A row of two avatars and a count of +3, for five people in all. A screen
reader would read +3 as plus 3, which does not say what is counted, so
`->aria("label", "3 more people")` gives it words to say instead. `->aria`
sets one of the attributes that a screen reader reads, on the node that
`AvatarGroupCount` returns.
