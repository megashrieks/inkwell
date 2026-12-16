# `ui/components/button.h`

A button is the thing a person clicks to make something happen: save a file,
close a dialog, start a search. `Button` builds one. You give it props, which
say how the button looks and what a click does, and then its label. For
example, `Button({.on_click = save}, "Save")` builds a button labeled Save
that calls your function `save` when it is clicked.

The other names on this page choose the look. `ButtonVariant` sets the colors,
`ButtonSize` sets the height, and `ButtonProps` holds both, next to the rest of
what a button needs. Each example below is a small function named `example`.
A test compiles every one of them, so a change to this header that breaks an
example fails that test.

```cpp
enum class ButtonVariant : u8 {
  Default, Destructive, Outline, Secondary, Ghost, Link, Count
};
```

The colors of a button. Pick one by what the button does:

| Variant | Looks like | Use it for |
|---|---|---|
| `Default` | A solid fill in the theme's main color | The main action on a screen, like Save |
| `Destructive` | A solid red fill | An action that deletes, like Delete file |
| `Outline` | A thin border, on the page color | A second action next to the main one, like Cancel |
| `Secondary` | A soft fill | A second action, where a border looks busy |
| `Ghost` | Only its label, until the pointer is over it | The buttons of a toolbar |
| `Link` | Underlined text in the main color | An action inside a sentence |

`Count` is not a look. It is the number of looks, 6.

```cpp
enum class ButtonSize : u8 {
  Default, Xs, Sm, Lg, Icon, IconXs, IconSm, IconLg, Count
};
```

The height of a button. A button with a label has one of four heights:

| Size | Height |
|---|---|
| `Xs` | 24 px |
| `Sm` | 28 px |
| `Default` | 32 px |
| `Lg` | 36 px |

A button that holds only an icon should be square. `IconXs`, `IconSm`, `Icon`
and `IconLg` are the same four heights, made as wide as they are tall: `Icon`
is 32 by 32 px.

An icon inside a button is 16 px, or 12 px at `Xs` and `IconXs`. An icon that
has a size class of its own, like `size-5`, keeps it.

`Count` is the number of sizes, 8.

Example (`type_ButtonVariant.inc`):

```cpp
#include "ui/components/button.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return button_classes(ButtonVariant::Destructive, ButtonSize::Xs);
}
```

This example shows `ButtonVariant` and `ButtonSize` at work, through
`button_classes`, which is explained further down. `button_classes` takes a
variant and a size, and returns the classes that a button with that look gets,
as one string. Here it returns the classes of an extra small destructive
button: first the classes that every button has, like `inline-flex` and
`rounded-none`, then the destructive fill,
`bg-destructive-fill text-destructive-foreground`, and last the 24 px height,
`h-6`.

```cpp
struct ButtonProps {
  ButtonVariant variant = ButtonVariant::Default;
  ButtonSize size = ButtonSize::Default;
  Str classes;
  bool disabled = false;
  Fn<void()> on_click;
  Tag as = Tag::Button;
};
```

Everything about one button, in one struct. You seldom write it out in full.
Name only the fields you change, as in
`{.variant = ButtonVariant::Outline, .disabled = true}`, and the others keep
their defaults:

| Field | What it does | Default |
|---|---|---|
| `variant` | The colors, from `ButtonVariant` | `Default` |
| `size` | The height, from `ButtonSize` | `Default` |
| `classes` | Your own classes, added after the button's. Where the two set the same thing, yours win: `"h-14"` makes the button 56 px tall | none |
| `disabled` | Shows the button in muted colors and turns it off: clicks and keys do nothing | `false` |
| `on_click` | The function to call on a click, or on Enter or Space while the button has the keyboard focus | none |
| `as` | The element to build. `Tag::A` gives a link that looks like a button: add its address with `->attr("href", url)` | `Tag::Button` |

Example (`type_ButtonProps.inc`):

```cpp
#include "ui/components/button.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

ButtonProps example() { return {.variant = ButtonVariant::Outline}; }
```

A `ButtonProps` that sets only `variant`. Every other field keeps its default
from the table above, so this describes a 32 px outline button. Clicking it
would do nothing, because it has no `on_click`.

```cpp
inline constexpr Str button_classes(ButtonVariant v, ButtonSize s);
```

Returns the classes of a button with the given variant and size, as one string.
`Button` calls it for you, so you need it only when you build an element of
your own that should look like a button. The page links of a pagination bar do
this: the link to the page you are on gets
`button_classes(ButtonVariant::Outline, size)`, and the other links get the
`Ghost` classes.

All 48 strings, one for each pair of a variant and a size, are made when your
program compiles. A call only looks one up.

Example: `type_ButtonVariant.inc`, above.

```cpp
template<typename... C> Node* Button(const ButtonProps& p, C&&... children);
```

Builds a button and returns its node. After the props come the contents of the
button, in order: its label, an icon, or both. The `...` in the declaration
means it takes as many as you give it. `Button({}, "Save")` is a button
labeled Save, and
`Button({.size = ButtonSize::Icon}, icon("", icons::Plus))` is a square
button that shows only a plus sign.

A button with only an icon has no words for a screen reader to say, so give it
some: `->aria("label", "Add")` on the node that `Button` returns.

Example (`Button.inc`):

```cpp
#include "ui/components/button.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Button(ButtonProps{.variant = ButtonVariant::Outline}, "Notes");
}
```

An outline button labeled Notes, as the picture shows. The props are
`{.variant = ButtonVariant::Outline}`, and `"Notes"` after them is the label.
It has no `on_click` yet, so clicking it does nothing.
