# `ui/components/carousel.h`

A carousel shows one slide at a time out of a few: photos of a trip, say, or
tips for someone who opens an app for the first time. `Carousel` builds one.
The slides sit side by side in a row as wide as the carousel, and you see one
of them. Under them is a row of three things: a round button with an arrow
pointing left, named Previous slide for a screen reader, the words Slide 1 of
3, and a round button named Next slide.

`Carousel` keeps which slide it shows, so it is more than a box, but you
still call it yourself, with no `component` around it: it keeps that number with
the state of the component that calls it.

Include `ui/events.h` and `ui/icons.h` before `ui/components/carousel.h`, as
the examples below do. The carousel uses names from both, such as the arrow
icons of its buttons, and its header does not include them yet.

```cpp
struct CarouselProps {
  u32 count;
  Str label = "Slides";
  Str classes;
};
```

Everything about one carousel, apart from its slides. Name the fields you
set, as in `{.count = 3, .label = "Trips"}`:

| Field | What it does | Default |
|---|---|---|
| `count` | How many slides there are. With 0, the carousel shows No slides and both buttons are disabled | none: always set it |
| `label` | The carousel's name for a screen reader, such as `"Trips"` | `"Slides"` |
| `classes` | Your own classes, added after the carousel's. Where the two set the same thing, yours win: `"w-80"` makes the carousel 320 px wide, instead of as wide as the space around it | none |

Example (`type_CarouselProps.inc`):

```cpp
#include "ui/events.h"
#include "ui/icons.h"
#include "ui/components/carousel.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  static constexpr Str kTips[] = {
      "Press Ctrl+N to start a new note.",
      "Drag a note onto a folder to move it there.",
      "Pin a note to keep it at the top of the list.",
  };
  CarouselProps tips{.count = 3, .label = "Tips", .classes = "w-80"};
  return Carousel(tips, [&](u32 i) {
    return div("flex h-28 flex-col justify-center gap-1 rounded-lg border px-6",
                  txt("text-sm text-muted-foreground", fmt("Tip %u", i + 1)),
                  txt("font-medium", kTips[i]));
  });
}
```

A carousel of three tips, named Tips, 320 px wide. `tips` holds its props.

The function after the props builds slide `i`, from 0. `div` builds a
plain box, with its classes first and its children after them: here a box
112 px tall (`h-28`), with corners rounded by 9 px (`rounded-lg`), a 1 px
border and 24 px of space at its left and right (`px-6`). `flex flex-col`
stacks its two lines, `justify-center` centers them from top to bottom, and
`gap-1` puts 4 px between them. `txt` builds a line of words, with its
classes first. `fmt("Tip %u", i + 1)` makes words the way `printf` does:
`%u` stands for `i + 1`, so the first slide says Tip 1. `kTips[i]` is the tip
of slide `i`.

A carousel starts at its first slide, so the Previous slide button is
disabled: softly filled, with no border, and a click on it does nothing.

```cpp
template<typename F> Node* Carousel(const CarouselProps& p, F&& slide, Site site = Site());
```

Builds a carousel and returns its node. After the props comes `slide`, a
function that takes the number of a slide, from 0, and returns its node.
`Carousel` calls it for every slide each time it draws, not only for the one
you see: the others wait beside it, out of sight. A screen reader skips them,
and Tab does not reach into them.

There are three ways to go to another slide:

- Click a button. The slides glide over in 300 ms. The Previous slide button
  is disabled on the first slide, and the Next slide button on the last.
- Drag the slides sideways, with the mouse, a finger or a pen. They follow
  the pointer, and past the first or the last slide they resist: dragged a
  whole slide too far, they move only about a third of a slide. When you let
  go, the carousel goes to the slide nearest to where the drag would come to
  rest at the speed you let go at. In a carousel 320 px wide, let go a third
  of the way to the next slide and it goes back. Flick it the same way at
  1000 px a second, and the slides carry on 99 px further, past halfway, so
  the carousel goes on to the next slide. Escape during a drag puts the slides
  back.
- Press Tab until the carousel itself has the keyboard focus, then the Left
  or Right arrow key. In a right-to-left layout, the arrows swap. The
  carousel draws no ring while it has the focus, so nothing shows when Tab
  reaches it.

If the keyboard focus is in the slide that goes away, such as on a link in
it, it moves to the carousel itself.

Leave out the last parameter, a `Site`. It records the place in your code
where you call `Carousel`, so that two carousels called from two places each
keep their own slide.

Example (`Carousel.inc`):

```cpp
#include "ui/events.h"
#include "ui/icons.h"
#include "ui/components/carousel.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

struct Trip {
  u32 id;
  Str place, dates;
};

auto example() {
  static constexpr Trip kTrips[] = {
      {7, "Lisbon", "3 to 9 May"},
      {12, "Kyoto", "14 to 21 June"},
      {31, "Oslo", "2 to 6 August"},
  };
  return Carousel({.count = 3, .label = "Trips", .classes = "w-96"}, [&](u32 i) {
    const Trip& trip = kTrips[i];
    return div("flex h-40 flex-col items-center justify-center gap-1 rounded-lg bg-muted",
                  txt("text-2xl font-semibold", trip.place),
                  txt("text-sm text-muted-foreground", trip.dates))
        ->key(trip.id);
  });
}
```

A carousel of three trips, 384 px wide. `kTrips` holds them: each `Trip` has
an ID, a place and its dates. The slide function picks trip `i` and builds a
box 160 px tall (`h-40`) in a soft fill (`bg-muted`), with the place in 24 px
semibold words (`text-2xl font-semibold`) over its dates. `items-center`
centers both lines from left to right.

`->key(trip.id)` gives each slide its trip's ID as its key. Do that when your
list can change: whatever a slide keeps, such as the state of a component in
it, then stays with its trip when trips come or go. Without a key, it would
stay at its place in the row, with whichever trip comes there.

The carousel itself keeps the number of the slide it shows, not the trip. If
it shows Kyoto, the second slide, and Lisbon goes away, it shows the trip
that is now second: Oslo.
