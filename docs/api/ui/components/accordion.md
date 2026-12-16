# `ui/components/accordion.h`

An accordion is a list of sections that open and close. Each section has a
title that you click, and under it a part that the title shows or hides. A
help page with one section per question is a common use. You build an
accordion from four components, each inside the one before: `Accordion` is
the list, `AccordionItem` is one section, and inside a section,
`AccordionTrigger` is the title and `AccordionContent` the part that opens.

You call these components directly with their props and
children, as in `AccordionTrigger({}, "Notes")`. Each call keeps its own
state in the component tree, so an accordion remembers which sections are
open with no code of yours. User-defined components of your own still mount
with `component`, as
[step 3 of the tutorial](../../../guide/keyed-list.md#step-3-many-tasks)
shows.

`Collapsible` is one section on its own, with no list around it: a
`CollapsibleTrigger` that opens and closes a `CollapsibleContent`. A Details
button that shows a few more lines under it is a collapsible.

```cpp
struct AccordionProps {
  bool multiple = false;
  bool collapsible = false;
  bool disabled = false;
  Str default_value;
  overlay::Controlled<Str> value;
  Fn<void(Str value)> on_value_change;  // valid during the call only: copy it to keep it, e.g. [s](Str v) { s.set(String(v)); }
  Str classes;
  void own();  // component() calls it: copies a String value (overlay::Controlled)
};
```

Everything about the accordion as a whole. Name only the fields you change.
By default one section is open at a time: opening a section closes the one
that was open, and a click on the open section does nothing, so it stays
open.

| Field | What it does | Default |
|---|---|---|
| `multiple` | Each section opens and closes on its own, so several can be open at once | `false` |
| `collapsible` | A click on the open section closes it, so every section can be closed. It matters only when `multiple` is `false` | `false` |
| `disabled` | Turns off every section: clicks do nothing, and the titles are drawn faded, at half opacity | `false` |
| `default_value` | The values of the sections open at the start, separated by spaces: `"notes"`, or `"notes photos"` with `multiple` | none, so all are closed |
| `value` | An `overlay::Controlled<Str>` holding the open section values. Leave unset for uncontrolled state; assign a string (including `""` for all closed) to control the open sections yourself, so clicks only call `on_value_change` and the accordion shows what `value` says | unset (uncontrolled) |
| `on_value_change` | The function to call when the open sections change. It gets their values, separated by spaces | none |
| `classes` | Your own classes, on the element that holds the sections: `"w-80"` makes the list 320 px wide | none |

The accordion reads `default_value` only the first time it renders, so
changing it later does nothing. To open a section from your code, assign
`value` (`.value = open.get()`).

The text that `on_value_change` gets is only good during the call. To keep
it, copy it into a `String`, as in `String(v)`.

```cpp
struct AccordionItemProps {
  Str value;
  bool disabled = false;
  Str classes;
};
```

One section. Its `value` is its name, which the accordion's `default_value`,
`value` and `on_value_change` use. Each section of an accordion needs its own
value, with no spaces in it, because a space separates two values in those
lists: `"notes"` and `"photos"`, but not `"my notes"`.

| Field | What it does | Default |
|---|---|---|
| `value` | The section's name, as above | none |
| `disabled` | Turns off this section alone | `false` |
| `classes` | Your own classes, added after the section's own. A section has a line under it, `border-b`, except the last one | none |

```cpp
struct AccordionPartProps {
  Str classes;
};
```

The props of `AccordionTrigger` and of `AccordionContent`. Their one field,
`classes`, adds your own classes after the part's own, and where the two set
the same thing, yours win: `{.classes = "text-base"}` makes the words of a
title 16 px instead of 14 px. On `AccordionContent`, your classes go on the box
around your content.

Example (`type_AccordionProps.inc`):

```cpp
#include "ui/components/accordion.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Accordion({.collapsible = true, .default_value = "notes"},
      AccordionItem({.value = "notes"},
          AccordionTrigger({}, "Notes"),
          AccordionContent({}, "Three drafts and a shopping list.")),
      AccordionItem({.value = "photos"},
          AccordionTrigger({}, "Photos"),
          AccordionContent({}, "Forty photos from the trip.")));
}
```

Two sections, Notes and Photos. Each `AccordionItem(...)` is one
section, and holds its title and its content. `.default_value = "notes"`
opens Notes at the start, so the picture shows its line of text, and its
arrow points up. Photos is closed, so only its title shows, with its arrow
pointing down. A thin line separates the two sections.

`.collapsible = true` lets a click on the title Notes close it, and then
both sections are closed. A click on Photos opens Photos and closes Notes.

```cpp
struct CollapsibleProps {
  bool default_open = false;
  overlay::Controlled<bool> open;
  bool disabled = false;
  Fn<void(bool open)> on_open_change;
  Str classes;
};
```

Everything about one collapsible. It starts closed.

| Field | What it does | Default |
|---|---|---|
| `default_open` | Opens it at the start | `false` |
| `open` | An `overlay::Controlled<bool>` controlling whether it is open. Leave unset for uncontrolled state; assign `true` or `false` to keep the open state yourself, so clicks only call `on_open_change` | unset (uncontrolled) |
| `disabled` | Turns off the trigger: clicks do nothing | `false` |
| `on_open_change` | The function to call on each click, with `true` when the collapsible opens and `false` when it closes | none |
| `classes` | Your own classes, on the element that holds the trigger and the content. It has none of its own | none |

Like `default_value` above, `default_open` is read only the first time the
collapsible renders.

```cpp
struct CollapsibleTriggerProps {
  Str classes;
  Str label;
};
```

The props of `CollapsibleTrigger`, the part you click. The trigger works in
one of two ways:

- Give it one child, as the example below gives it a `Button`, and that child
  becomes the trigger, with its own look. The props are not used then.
- Give it no child, and it makes a plain button that shows `label`, with your
  `classes` on it and no look of its own:
  `{.classes = "underline", .label = "Details"}` is the word Details,
  underlined.

The child must be an element, like the node that `Button` returns. A child
made with `component` is a component, not an element, so the trigger leaves it
out and makes the plain button instead.

```cpp
struct CollapsibleContentProps {
  Str classes;
};
```

The props of `CollapsibleContent`. Its one field, `classes`, goes on the box
around your content, which has no classes of its own. So by default the
content shows and hides at once. To make it slide open and shut like a
section of an accordion, give it
`overflow-hidden data-[state=open]:animate-collapsible-down data-[state=closed]:animate-collapsible-up`.
A class after `data-[state=open]:` applies only while the content is open,
and the two animations open it in 200 ms and close it in 150 ms. The theme
page lists the [animation classes](../../../theme.md#animation-classes).

Example (`type_CollapsibleProps.inc`):

```cpp
#include "ui/components/accordion.h"
#include "ui/components/button.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Collapsible({.default_open = true},
      CollapsibleTrigger({},
          Button({.variant = ButtonVariant::Outline}, "Details")),
      CollapsibleContent({.classes = "pt-2 text-sm"}, "Three drafts, saved today."));
}
```

A Details button with one line of text under it. `.default_open = true`
opens the collapsible at the start, which is why the picture shows the text.
A click on Details hides the text, and another click shows it again.

The trigger is a `Button` from `ui/components/button.h`, so it keeps the
outline look of a button. In the content's classes, `pt-2` leaves 8 px of
space above the text and `text-sm` sets its size to 14 px.

```cpp
template<typename... C> LibraryNode<detail::Accordion> Accordion(const AccordionProps& p, C&&... children);
```

Builds the accordion and returns its node. Its children are its sections,
each built with `AccordionItem(...)`. It keeps the values of the open
sections from one render to the next, unless `value` is set.

It also gives the titles more keys. While a title has the keyboard focus, the
Down and Up arrows move the focus to the next or the previous title. Down on
the last title moves it to the first, and Up on the first moves it to the
last. Home moves it to the first title, and End to the last. A title that is
turned off is skipped.

```cpp
template<typename... C> LibraryNode<detail::AccordionItem> AccordionItem(const AccordionItemProps& p, C&&... children);
```

Builds one section and returns its node. Its children are its
`AccordionTrigger` and its `AccordionContent`, in that order. It asks the
accordion around it whether it is open, so it works only inside an
`Accordion`.

```cpp
template<typename... C> LibraryNode<detail::AccordionTrigger> AccordionTrigger(const AccordionPartProps& p, C&&... children);
```

Builds the title of a section and returns its node. Its children are the
words of the title, such as `"Notes"`. The title is a button, so a click, or
Enter or Space while it has the keyboard focus, opens or closes its section.
The words are 14 px and medium weight, with 16 px of space above and below
them, and are underlined while the pointer is over them. At the right end is
a 16 px arrow that points down, and turns to point up while the section is
open.

The button sits inside a heading, `h3`, so a screen reader that lists the
headings of a window lists the titles too. The button also tells the screen
reader whether its section is open.

```cpp
template<typename... C> LibraryNode<detail::AccordionContent> AccordionContent(const AccordionPartProps& p, C&&... children);
```

Builds the part of a section that opens and returns its node. Its children
are what the section shows, in 14 px text with 16 px of space under it. The
part slides open in 200 ms and shut in 150 ms. A section that is open when
it first appears does not slide: it shows open at once, as in the picture
above.

While its section is closed, the content is not shown or mounted in the
tree, so child components made with `component` do not run until the section
opens. The content is mounted when the section opens, and removed when its
closing slide ends.

Example: `type_AccordionProps.inc`, above.

```cpp
template<typename... C> LibraryNode<detail::Collapsible> Collapsible(const CollapsibleProps& p, C&&... children);
```

Builds a collapsible and returns its node. Its children are a
`CollapsibleTrigger` and a `CollapsibleContent`, and anything else you want
around them. It keeps whether it is open from one render to the next, unless
`open` is set.

```cpp
template<typename... C> LibraryNode<detail::CollapsibleTrigger> CollapsibleTrigger(const CollapsibleTriggerProps& p, C&&... children);
```

Builds the part you click and returns its node: your child, or a plain
button, as `CollapsibleTriggerProps` explains. A click on it opens a closed
collapsible, or closes an open one. It also tells a screen reader whether the
content is open.

```cpp
template<typename... C> LibraryNode<detail::CollapsibleContent> CollapsibleContent(const CollapsibleContentProps& p, C&&... children);
```

Builds the part that opens and returns its node. Its children show while the
collapsible is open. When it closes, they are removed: at once, or, with the
animation classes that `CollapsibleContentProps` names, when the slide ends.

Example: `type_CollapsibleProps.inc`, above.
