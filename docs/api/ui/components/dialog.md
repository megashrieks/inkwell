# `ui/components/dialog.h`

A dialog is a box that opens over the page and holds a person's attention
until they answer it: a question before a list is deleted, a short form, or
the details of one item. This header builds three kinds:

- `Dialog`, a box in the middle of the window, for a form or some
  information. A click outside it closes it.
- `AlertDialog`, a box in the middle of the window that asks a person to
  confirm an action. Only its buttons and Escape close it.
- `Sheet`, a panel that slides in from a side of the window, for a menu,
  the details of an item or settings.

Each one is made of parts that you nest, the way rows and cells make a
table. The root, such as `Dialog`, keeps whether the dialog is open and
draws nothing itself. Inside it go a trigger, the button that opens the
dialog, and a content, the box itself, which shows only while the dialog is
open. Inside the box go a header with a title and a description, your own
children, and a footer with the buttons.

Call every part directly without `component`: stateful parts (`Dialog`,
`AlertDialog`, `Sheet`, triggers, contents, titles, descriptions, close parts,
and alert dialog buttons) mount themselves via `LibraryComponent` (`component`
internally) so each call keeps its own place in the tree and finds its root
above it. The headers, footers, and `AlertDialogMedia` are plain boxes taking
a `DialogPartProps` struct (or `DialogFooterProps` for `DialogFooter`), as in
`DialogHeader({}, title, description)`.

The props come first on this page, then the functions. The first example,
under `DialogProps`, is a whole dialog with every part. The others each show
one part or one field.

```cpp
struct DialogProps {
  overlay::Controlled<bool> open;
  bool default_open = false;
  Fn<void(bool open)> on_open_change;
  bool modal = true;
};
```

The open state of a `Dialog` or a `Sheet`. Name the fields you set, as in
`{.default_open = true}`:

| Field | What it does | Default |
|---|---|---|
| `open` | Set it, as in `.open = shown.get()`, to keep the state yourself: the dialog shows while it is `true`, and its parts only ask you to change it, through `on_open_change` | unset: the dialog keeps the state |
| `default_open` | Whether a dialog that keeps its own state starts open. Only the first render reads it | `false` |
| `on_open_change` | Called with the new state when a part opens or closes the dialog: `true` after a click on the trigger, `false` after Escape or a click on a close button | none |
| `modal` | `true` covers the page with a dark layer and blocks it until the dialog closes. `false` leaves the page usable, as the last paragraph here says | `true` |

To keep the state yourself, store it with `use_state`, which keeps one
value for your component from one render to the next and returns a
`StateHandle`, a handle to it:
`StateHandle<bool> shown = use_state(false);`. Then give the dialog
`.open = shown.get(), .on_open_change = [shown](bool o) { shown.set(o); }`.
`shown.get()` reads the value. The function after it is a lambda, a function
with no name, and `[shown]` copies the handle into it: when a part asks for
a change, `shown.set(o)` stores it and draws your component again. Now
`shown.set(true)` in a menu item opens the dialog from anywhere. The dialog
calls `on_open_change` only when the state changes, and never for a change
that you make yourself.

With `.modal = false` there is no dark layer, and a person can go on
clicking and typing in the page while the dialog shows. A click in the page
does what it does there, and also closes the dialog. A click on the trigger
closes it too, since the trigger switches it. Tab and Shift+Tab still go
around the buttons and fields of the dialog only, as in a modal one. The
example under `SheetClose` shows a sheet that is not modal.

Example (`type_DialogProps.inc`):

```cpp
#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

static Node* shortcut(Str action, Str keys) {
  return div("flex justify-between", txt("", action), txt("text-muted-foreground", keys));
}

Node* example() {
  return Dialog({},
              DialogTrigger({},
                   Button({.variant = ButtonVariant::Outline}, "Shortcuts")),
              DialogContent({.classes = "sm:max-w-sm"},
                   DialogHeader({}, DialogTitle({}, "Keyboard shortcuts"),
                                DialogDescription({}, "These keys work on every page.")),
                   div("grid gap-2 text-sm",
                          shortcut("New note", "Ctrl+N"),
                          shortcut("Search notes", "Ctrl+K"),
                          shortcut("Close the note", "Ctrl+W")),
                   DialogFooter({}, DialogClose({}, Button({}, "Got it")))));
}
```

A dialog that lists three keyboard shortcuts, opened by the button
Shortcuts. The picture shows it open, after a click on the button.

`shortcut` is a helper that builds one row. `div` builds a plain box,
with its classes first and its children after them, and `txt` builds a
line of words, with its classes first. `flex justify-between` puts the
action at the left end of the row and its keys at the right end, and
`text-muted-foreground` gives the keys a softer color.

`Dialog(DialogProps{}, ...)` builds the root, which keeps whether the
dialog is open: closed at first, as `DialogProps{}` sets no field. Its two
children are the trigger and the content.

`DialogTrigger(DialogTriggerProps{}, Button(...))` makes a button the
trigger. `Button` builds a button from its props and its label, and
`.variant = ButtonVariant::Outline` gives it a thin border, as the
[button page](button.md) shows. The button is the only child of the trigger,
so it becomes the trigger itself and keeps its look: a click on it opens the
dialog.

`DialogContent(...)` builds the box, and its children show only while
the dialog is open. The box is 512 px wide in a window at least 640 px wide,
and `.classes = "sm:max-w-sm"` makes it 384 px there instead, as in the
picture: `sm:` means in a window at least 640 px wide, and `max-w-sm` means
at most 384 px wide.

Inside the box, `DialogHeader` holds the title, `DialogTitle`, over the
description, `DialogDescription`. Both take `DialogTextProps{}` and then
their words. A screen reader says the title as the name of the dialog, and
the description after it. The rows come next, in a grid with 8 px between
them (`gap-2`), in 14 px letters (`text-sm`). Last, `DialogFooter` holds the
buttons at the right end, and `DialogClose` makes the button Got it close
the dialog.

The X in the top right corner comes with the box. It closes the dialog, as
Escape and a click on the dark layer do. Then the keyboard focus goes back
to Shortcuts, so that a person who works with the keyboard goes on from
where they were.

```cpp
using SheetProps = DialogProps;
```

The same struct as `DialogProps`, under the name that `Sheet` takes: the
same four fields, with the same defaults. `SheetProps{}` gives a sheet that
keeps its own state, starts closed, and darkens and blocks the page while it
is open. `{.modal = false}` gives a sheet that leaves the page usable, as in
the example under `SheetClose`.

Example (`type_SheetProps.inc`):

```cpp
#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

static Node* fact(Str name, Str value) {
  return div("flex justify-between", txt("text-muted-foreground", name), txt("", value));
}

Node* example() {
  return Sheet({},
              SheetTrigger({},
                   Button({.variant = ButtonVariant::Outline}, "Details")),
              SheetContent({},
                   SheetHeader({}, SheetTitle({}, "Groceries"),
                               SheetDescription({}, "A list in Home.")),
                   div("grid gap-3 px-4 text-sm",
                          fact("Created", "June 2, 2026"),
                          fact("Changed", "June 8, 2026"),
                          fact("Items", "12")),
                   SheetFooter({}, SheetClose({}, Button({}, "Done")))));
}
```

A sheet with the details of a list, opened by the button Details. The
picture shows it open: a panel along the right side of the window, over a
dark layer.

The parts are those of a dialog, named for a sheet. `Sheet(...)`
builds the root, and `SheetTrigger` makes the button Details its trigger.
`SheetContent` is the panel. With `SheetContentProps{}` it is on the right,
as tall as the window, and 75% as wide as the window, but at most 384 px in
a window at least 640 px wide: 384 px here, in a window 720 px wide.
`SheetHeader` holds the title, `SheetTitle`, over the description,
`SheetDescription`, with 16 px of space inside its edges.

`fact` builds one row of the details: the name at the left, in the softer
color, and the value at the right. The rows get `px-4`, 16 px at their left
and right, as the header has, so that their edges line up with the title.
`SheetFooter` sits at the bottom of the panel and holds Done, which
`SheetClose` makes close the sheet. In a footer, a button is as wide as the
panel, less 16 px on each side.

```cpp
struct AlertDialogProps {
  overlay::Controlled<bool> open;
  bool default_open = false;
  Fn<void(bool open)> on_open_change;
};
```

The open state of an `AlertDialog`: the fields of `DialogProps` without
`modal`. An alert dialog is always modal. A dark layer covers the page and
blocks it, and a click on that layer does not close the dialog: only its
buttons and Escape do, so a person has to answer the question.

| Field | What it does | Default |
|---|---|---|
| `open` | Set it to keep the state yourself, as for `DialogProps` | unset: the dialog keeps the state |
| `default_open` | Whether a dialog that keeps its own state starts open. Only the first render reads it | `false` |
| `on_open_change` | Called with the new state when a part opens or closes the dialog | none |

Example (`type_AlertDialogProps.inc`):

```cpp
#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return AlertDialog({},
              AlertDialogTrigger({},
                   Button({.variant = ButtonVariant::Destructive}, "Delete list")),
              AlertDialogContent({},
                   AlertDialogHeader({}, AlertDialogTitle({}, "Delete this list?"),
                                     AlertDialogDescription({},
                                          "Its 12 items go with it. You cannot undo this.")),
                   AlertDialogFooter({}, AlertDialogCancel({}, "Cancel"),
                                     AlertDialogAction({}, "Delete"))));
}
```

An alert dialog that asks before it deletes a list, opened by the button
Delete list. The picture shows it open.

The parts are those of `Dialog`, with `AlertDialog` in their names.
`ButtonVariant::Destructive` gives the trigger a solid red fill
(`bg-destructive-fill text-destructive-foreground`), the look of a button
that deletes. `AlertDialogContent` is the box, 512 px wide.
`AlertDialogHeader` holds the title, `AlertDialogTitle`, and the
description, `AlertDialogDescription`, and in a window at least 640 px wide
their words start at the left, as here.

`AlertDialogFooter` holds the two answers, in a row at the right end.
`AlertDialogCancel` builds the button Cancel, with a thin border, and
`AlertDialogAction` builds Delete, in the theme's main color. Each takes its
props and then its label, and both close the dialog.

When the dialog opens, the keyboard focus goes to Cancel, so that Enter,
pressed out of habit, cancels instead of deleting. Delete only closes the
dialog here: the deleting itself goes in its `on_click`, as in the example
under `AlertDialogActionProps`.

```cpp
struct DialogTriggerProps {
  Str classes;
};
```

The props of a trigger: `DialogTrigger`, `AlertDialogTrigger` and
`SheetTrigger` take them. When the trigger has one child and that child is
an element, such as a `Button`, the element itself becomes the trigger and
keeps its look, and `classes` is not used. Otherwise the trigger is a plain
button with `classes`, around its children: give it the string `"Restore"`,
and it is a button with that word on it.

| Field | What it does | Default |
|---|---|---|
| `classes` | The classes of the plain button that the trigger builds when its child is not one element. That button has no look of its own, no border, no fill and no focus ring, so give it the ones it needs, as the example under `AlertDialogTrigger` does | none |

Either way, a screen reader hears the trigger as a button that opens a
dialog, and whether the dialog is open now.

```cpp
using DialogCloseProps = DialogTriggerProps;
```

The same struct as `DialogTriggerProps`, for the close parts, `DialogClose`
and `SheetClose`. They follow the same rule: a single element child, such as
a `Button`, becomes the close part and keeps its look, and anything else
goes inside a plain button with `classes`, as the words Hide help do in the
example under `SheetClose`.

```cpp
struct DialogContentProps {
  Str classes;
  bool show_close_button = true;
  Fn<void(Event&)> on_open_auto_focus;
  Fn<void(Event&)> on_close_auto_focus;
  Fn<void(Event&)> on_escape_key_down;
  Fn<void(Event&)> on_pointer_down_outside;
  Fn<void(Event&)> on_interact_outside;
};
```

Everything about the box of a `Dialog`. Name the fields you set, as in
`{.classes = "sm:max-w-sm", .show_close_button = false}`:

| Field | What it does | Default |
|---|---|---|
| `classes` | Your classes, added after the box's own. When the two set the same thing under the same condition, yours win: `"sm:max-w-sm"` makes the box 384 px wide in a window at least 640 px wide, instead of 512 px | none |
| `show_close_button` | Whether the box has an X in its top right corner, 16 px from the top and from the right edge, that closes the dialog. A screen reader calls it Close | `true` |
| `on_open_auto_focus` | Called when the dialog opens, before the keyboard focus moves into the box. Call `e.prevent_default()` in it to leave the focus where it is | none |
| `on_close_auto_focus` | Called when the dialog closes, before the focus goes back to the trigger. `e.prevent_default()` leaves the focus where it is | none |
| `on_escape_key_down` | Called when Escape is about to close the dialog. `e.prevent_default()` keeps it open | none |
| `on_pointer_down_outside` | Called when a press lands outside the box, as on the dark layer, before the dialog closes. `e.prevent_default()` keeps it open | none |
| `on_interact_outside` | Called after `on_pointer_down_outside`, and also when the keyboard focus goes outside a dialog that is not modal. `e.prevent_default()` keeps it open | none |

Each callback takes an `Event&`, `e`, the event that is about to close the
dialog or move the focus. A form with changes that are not saved yet can
ask first: in `on_escape_key_down`, call `e.prevent_default()` and open an
alert dialog that asks whether to throw the changes away.

Example: `type_DialogProps.inc`, above.

```cpp
struct SheetContentProps {
  Str classes;
  Side side = SideRight;
  bool show_close_button = true;
  Fn<void(Event&)> on_open_auto_focus;
  Fn<void(Event&)> on_close_auto_focus;
  Fn<void(Event&)> on_escape_key_down;
  Fn<void(Event&)> on_pointer_down_outside;
  Fn<void(Event&)> on_interact_outside;
  Fn<void(Event&)> on_key_down;
};
```

Everything about the panel of a `Sheet`: the fields of `DialogContentProps`,
plus `side` and `on_key_down`. Name the fields you set, as in
`{.side = SideLeft}`:

| Field | What it does | Default |
|---|---|---|
| `classes` | Your classes, added after the panel's own: `"sm:max-w-md"` lets a panel on the right or the left grow to 448 px, instead of 384 px | none |
| `side` | The edge of the window that the panel lies along and slides in from: `SideRight`, `SideLeft`, `SideTop` or `SideBottom`. These are the sides of the window, so `SideRight` stays on the right in a language written from right to left | `SideRight` |
| `show_close_button` | Whether the panel has an X in its top right corner, 16 px from the top and from the right edge, that closes the sheet | `true` |
| `on_open_auto_focus`, `on_close_auto_focus`, `on_escape_key_down`, `on_pointer_down_outside`, `on_interact_outside` | The same callbacks as in `DialogContentProps` | none |
| `on_key_down` | Called for each key pressed while the keyboard focus is in the panel, with the key in `e.key`: `e.key == Key::Enter` is true for Enter | none |

Example (`type_SheetContentProps.inc`):

```cpp
#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Sheet({},
              SheetTrigger({},
                   Button({.variant = ButtonVariant::Outline}, icon("", icons::Share2), "Share")),
              SheetContent({.side = SideBottom, .show_close_button = false},
                   SheetHeader({}, SheetTitle({}, "Share Groceries"),
                               SheetDescription({},
                                    "Anyone with the link can read the list.")),
                   div("flex gap-2 px-4 pb-4",
                          SheetClose({},
                               Button({}, icon("", icons::Link), "Copy link")),
                          SheetClose({},
                               Button({.variant = ButtonVariant::Outline}, icon("", icons::Mail),
                                      "Email")),
                          SheetClose({},
                               Button({.variant = ButtonVariant::Ghost}, "Cancel")))));
}
```

A sheet that slides up from the bottom of the window to share a list,
opened by the button Share. `.side = SideBottom` puts the panel along the
bottom, as wide as the window and as tall as its children.
`.show_close_button = false` leaves out the X, since Cancel does the same.

`icon` draws an icon, with its classes first: `icons::Share2` is one of
the icons of [`ui/icons.h`](../icons.md), and in a button an icon is 16 px,
6 px from the label. Each of the three buttons is inside its own
`SheetClose`, so each one closes the sheet. In an app, Copy link and Email
would also have an `on_click` that does their job. `ButtonVariant::Ghost`
shows only the label of Cancel, until the pointer is over it.

The row of buttons gets `px-4 pb-4`, 16 px at its sides and at its bottom,
as the header has, and `gap-2` puts 8 px between the buttons.

```cpp
enum class AlertDialogSize : u8 {
  Default, Sm
};
```

The size of the box of an alert dialog: the value of `size` in
`AlertDialogContentProps`.

| Size | What a person sees |
|---|---|
| `Default` | A box 512 px wide in a window at least 640 px wide, with the words of the header at the left and the buttons in a row at the right end. In a narrower window, everything is centered and the buttons are stacked, the last one on top |
| `Sm` | A box 320 px wide in any window, with everything centered and the buttons side by side, in two columns of the same width |

Example (`type_AlertDialogSize.inc`):

```cpp
#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

constexpr auto example = AlertDialogSize::Sm;
```

`AlertDialogSize::Sm`, the small size, as a constant.
`constexpr auto example = AlertDialogSize::Sm;` makes `example` a constant
that the compiler knows, and `auto` gives it the type of its value,
`AlertDialogSize`. A real dialog sets the size in its content, as
`AlertDialogContentProps{.size = AlertDialogSize::Sm}`, which the next
example does.

```cpp
struct AlertDialogContentProps {
  Str classes;
  AlertDialogSize size = AlertDialogSize::Default;
  Fn<void(Event&)> on_open_auto_focus;
  Fn<void(Event&)> on_close_auto_focus;
  Fn<void(Event&)> on_escape_key_down;
};
```

Everything about the box of an `AlertDialog`. Name the fields you set, as in
`{.size = AlertDialogSize::Sm}`:

| Field | What it does | Default |
|---|---|---|
| `classes` | Your classes, added after the box's own | none |
| `size` | The size of the box, from `AlertDialogSize` | `Default` |
| `on_open_auto_focus` | Called when the dialog opens, before the keyboard focus moves to its cancel button. `e.prevent_default()` leaves the focus where it is | none |
| `on_close_auto_focus` | Called when the dialog closes, before the focus goes back to the trigger. `e.prevent_default()` leaves it where it is | none |
| `on_escape_key_down` | Called when Escape is about to close the dialog. `e.prevent_default()` keeps it open, so that only the buttons close it | none |

There is no X and no `show_close_button`, and there is nothing to call for a
press outside the box: such a press never closes an alert dialog.

Example (`type_AlertDialogContentProps.inc`):

```cpp
#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return AlertDialog({},
              AlertDialogTrigger({},
                   Button({.variant = ButtonVariant::Outline}, "Sign out")),
              AlertDialogContent({.size = AlertDialogSize::Sm},
                   AlertDialogHeader({}, AlertDialogTitle({}, "Sign out?"),
                                     AlertDialogDescription({},
                                          "Notes not yet synced stay on this device.")),
                   AlertDialogFooter({}, AlertDialogCancel({}, "Stay"),
                                     AlertDialogAction({}, "Sign out"))));
}
```

A small alert dialog that asks before it signs a person out.
`.size = AlertDialogSize::Sm` makes the box 320 px wide and centers the
title and the description. The footer puts its two buttons side by side, in
two columns of the same width: Stay at the left, as it comes first in the
code, and Sign out at the right. The picture shows the dialog open, after a
click on the button Sign out.

```cpp
struct DialogTextProps {
  Str classes;
};
```

The props of a title or a description: `DialogTitle`, `DialogDescription`,
`AlertDialogTitle`, `AlertDialogDescription`, `SheetTitle` and
`SheetDescription` all take them. `DialogTextProps{}` keeps the part's own
look.

| Field | What it does | Default |
|---|---|---|
| `classes` | Your classes, added after the part's own: `"text-destructive"` makes a title red, as in the example under `AlertDialogTitle` | none |

Example: `type_DialogProps.inc`, above.

```cpp
struct DialogFooterProps {
  Str classes;
  bool show_close_button = false;
};
```

The props of `DialogFooter`. Name the fields you set, as in
`{.show_close_button = true}`:

| Field | What it does | Default |
|---|---|---|
| `classes` | Your classes, added after the footer's own | none |
| `show_close_button` | `true` adds a button with a thin border, Close, after your children. It closes the dialog, as a `DialogClose` does | `false` |

Example (`type_DialogFooterProps.inc`):

```cpp
#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Dialog({.default_open = true},
              DialogTrigger({},
                   Button({.variant = ButtonVariant::Ghost}, "What's new")),
              DialogContent({},
                   DialogHeader({}, DialogTitle({}, "New in version 2.4"),
                                DialogDescription({},
                                     "Lists can hold pictures now, and search finds the words in them.")),
                   DialogFooter({.show_close_button = true})));
}
```

A dialog that opens by itself to tell what is new in an app.
`DialogProps{.default_open = true}` opens it on the first render, so the
picture shows it open without a click. The trigger, What's new, opens it
again later: `ButtonVariant::Ghost` shows only its label until the pointer
is over it.

`DialogFooter({.show_close_button = true})` has no children of its own,
so its only button is Close, at the right end. The X in the corner, Escape
and a click on the dark layer close the dialog too.

```cpp
struct AlertDialogActionProps {
  ButtonVariant variant = ButtonVariant::Default;
  ButtonSize size = ButtonSize::Default;
  Str classes;
  bool disabled = false;
  Fn<void(Event&)> on_click;
};
```

The props of `AlertDialogAction`, the button that confirms. Name the fields
you set, as in `{.variant = ButtonVariant::Destructive}`:

| Field | What it does | Default |
|---|---|---|
| `variant` | The colors of the button, from `ButtonVariant`: `Destructive` for an action that deletes | `Default`: the theme's main color |
| `size` | The height, from `ButtonSize` | `Default`: 32 px |
| `classes` | Your classes, added after the button's own | none |
| `disabled` | Shows the button in muted colors and turns it off: a click does nothing, and the dialog stays open | `false` |
| `on_click` | Called on a click, before the dialog closes, with the click as `e`. Call `e.prevent_default()` in it to keep the dialog open, say when a name typed in the dialog is empty | none |

Example (`type_AlertDialogActionProps.inc`):

```cpp
#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  StateHandle<int> notes = use_state(4);
  return div("flex items-center gap-4",
                AlertDialog({},
                     AlertDialogTrigger({},
                          Button({.variant = ButtonVariant::Outline, .disabled = notes.get() == 0},
                                 icon("", icons::Trash2), "Empty trash")),
                     AlertDialogContent({},
                          AlertDialogHeader({}, AlertDialogTitle({}, "Empty the trash?"),
                                            AlertDialogDescription({},
                                                 fmt("Its %d notes are deleted for good.", notes.get()))),
                          AlertDialogFooter({}, AlertDialogCancel({}, "Cancel"),
                                            AlertDialogAction({
                                                     .variant = ButtonVariant::Destructive,
                                                     .on_click = [notes](Event&) { notes.set(0); }},
                                                 "Empty trash")))),
                txt("text-sm text-muted-foreground", fmt("Notes in the trash: %d", notes.get())));
}
```

A trash that holds 4 notes, a button that empties it after a question, and
a line that counts the notes left. The picture shows the dialog open, after
a click on Empty trash.

`use_state(4)` keeps one `int` for the example, starting at 4, and
returns a `StateHandle<int>`, `notes`, and `notes.get()` reads it. `fmt`
makes words the way `printf` does: in
`"Its %d notes are deleted for good."`, `%d` stands for the whole number
after it, so the description reads Its 4 notes are deleted for good.

The action's `.on_click` is `[notes](Event&) { notes.set(0); }`, a lambda
that takes the click and stores 0. The dialog closes after it, and the
example draws again: the line reads Notes in the trash: 0, and the trigger
takes the muted colors and does nothing, since
`.disabled = notes.get() == 0`.
`icon("", icons::Trash2)` puts a trash can in front of the trigger's
label.

```cpp
struct AlertDialogCancelProps {
  ButtonVariant variant = ButtonVariant::Outline;
  ButtonSize size = ButtonSize::Default;
  Str classes;
  bool disabled = false;
  Fn<void(Event&)> on_click;
};
```

The props of `AlertDialogCancel`, the button that cancels. The fields are
those of `AlertDialogActionProps`, but the variant is `Outline` by default,
a thin border on the page color, so that the cancel button looks quieter
than the action:

| Field | What it does | Default |
|---|---|---|
| `variant` | The colors of the button, from `ButtonVariant` | `Outline` |
| `size` | The height, from `ButtonSize` | `Default`: 32 px |
| `classes` | Your classes, added after the button's own | none |
| `disabled` | Shows the button in muted colors and turns it off | `false` |
| `on_click` | Called on a click, before the dialog closes. `e.prevent_default()` keeps it open | none |

Example (`type_AlertDialogCancelProps.inc`):

```cpp
#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return AlertDialog({},
              AlertDialogTrigger({},
                   Button({.variant = ButtonVariant::Outline}, "Close draft")),
              AlertDialogContent({},
                   AlertDialogHeader({}, AlertDialogTitle({}, "Discard this draft?"),
                                     AlertDialogDescription({},
                                          "The words you wrote since 9:41 are lost.")),
                   AlertDialogFooter({},
                                     AlertDialogCancel({.variant = ButtonVariant::Default},
                                          "Keep editing"),
                                     AlertDialogAction({.variant = ButtonVariant::Destructive},
                                          "Discard"))));
}
```

An alert dialog where staying is the safe answer, and the one most people
want. `.variant = ButtonVariant::Default` gives Keep editing the theme's
main color, and `ButtonVariant::Destructive` gives Discard a solid red fill.
Keep editing is still the cancel button: the keyboard focus goes to it when
the dialog opens, so Enter keeps the draft. The picture shows the dialog
open, after a click on Close draft.

```cpp
template<typename... C> LibraryNode<detail::Dialog> Dialog(const DialogProps& p, C&&... children);
```

Builds the root of a dialog and returns its node. It keeps whether the
dialog is open, as `p` says, and draws nothing itself: its children do. Call
it directly as `Dialog(DialogProps{...}, trigger, content)` so each
dialog keeps its own state, and put a `DialogTrigger` and a `DialogContent`
in it. The trigger can sit anywhere inside the root, in a row with other
things for instance, as in the example under `SheetClose`.

The root also ties the parts together for a screen reader: the trigger
points to the box, and the box points to its title and its description.

```cpp
template<typename... C> LibraryNode<detail::DialogTrigger> DialogTrigger(const DialogTriggerProps& p, C&&... children);
```

Builds the trigger of a dialog: its only child when that is an element,
such as a `Button`, or else a plain button with `p.classes` around its
children. A click on it switches the dialog: it opens a closed dialog, and
closes an open one that is not modal. Enter and Space click it while it has
the keyboard focus, as they click any button. A screen reader hears that it
opens a dialog, and whether the dialog is open now.

```cpp
template<typename... C> LibraryNode<detail::DialogContent> DialogContent(const DialogContentProps& p, C&&... children);
```

Builds the box of a dialog and returns its node. While the dialog is
closed, it returns nothing, and stateful child components inside it do not
run. The box draws in a layer above the page, so it covers the page and
never moves it:

- A modal dialog puts a black layer at 40% strength over the whole window.
  The page under it takes no clicks, keys or scrolling until the dialog
  closes.
- The box sits in the middle of the window, 512 px wide in a window at
  least 640 px wide, else 32 px narrower than the window. It has the page
  color, #FAFAFA in light mode and #09090B in dark mode, a 1 px border,
  sharp corners (`rounded-none`), a shadow, and 24 px of space inside its
  edges. Its children are stacked, with 16 px between them.
- It fades in and grows from 95% of its size in 200 ms, and does the
  reverse when it closes. The page takes clicks again as soon as the
  closing starts.

When the dialog opens, the keyboard focus moves to the first button or
field in the box, skipping links, or to the box itself when it has none.
Tab and Shift+Tab go around the buttons and fields of the box and do not
leave it. When the dialog closes, the focus goes back to the trigger.

What closes it:

- Escape, while the dialog is the top layer. With a menu open in the
  dialog, the first Escape closes the menu.
- A press outside the box, as on the dark layer, with the main mouse
  button. A right click, or a click with Ctrl held, does not close a modal
  dialog.
- The X, a `DialogClose`, or the trigger of a dialog that is not modal.

A screen reader hears the box as a dialog, named by its `DialogTitle` and
described by its `DialogDescription`. In a language written from right to
left, set with a [`DirectionProvider`](direction.md), the box takes that
direction, and the X moves to the top left corner.

```cpp
template<typename... C> LibraryNode<detail::DialogClose> DialogClose(const DialogCloseProps& p, C&&... children);
```

Builds a close part: its only child when that is an element, such as a
`Button`, or else a plain button with `p.classes` around its children. A
click on it closes the dialog, unless a click handler of the child, added
with `->on(EventType::Click, ...)`, called `e.prevent_default()`. A
`DialogClose` closes a `Sheet` too, since a sheet is a dialog.

```cpp
template<typename... C> LibraryNode<detail::DialogTitle> DialogTitle(const DialogTextProps& p, C&&... children);
```

Builds the title of a dialog: a heading, an `h2` element, in 18 px semibold
letters, its line as tall as its letters (`leading-none`). A screen reader
says it as the name of the dialog. Give every dialog a title, even one that
the screen does not show: with `"sr-only"` in `classes`, only a screen
reader finds it.

```cpp
template<typename... C> LibraryNode<detail::DialogDescription> DialogDescription(const DialogTextProps& p, C&&... children);
```

Builds the description of a dialog: a paragraph in 14 px letters, in the
softer color, #64646D in light mode. A screen reader says it after the name
of the dialog. It can hold more than words: in the example under
`AlertDialogDescription`, one word of it is bolder than the rest.

Example: `type_DialogProps.inc`, above.

```cpp
struct DialogPartProps {
  Str classes;
};
```

Props shared by the structural box helpers `DialogHeader`, `AlertDialogHeader`,
`AlertDialogFooter`, `AlertDialogMedia`, `SheetHeader`, and `SheetFooter`. Its
single `classes` field (default empty) appends utility classes after each
part's built-in layout classes so yours win on conflict. Pass `{}` for defaults
or `{.classes = "..."}` to override alignment or spacing.

```cpp
template<typename... C> Node* DialogHeader(const DialogPartProps& p, C&&... children);
```

Builds a box for the title and the description, a column with 8 px between
them, and returns its node. In a window at least 640 px wide its words
start at the left. In a narrower window they are centered, as the picture
below shows. Pass a `DialogPartProps` struct before the children, as
`DialogHeader({}, title, description)`.

Example (`DialogHeader.inc`):

```cpp
#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Dialog({},
              DialogTrigger({}, Button({}, icon("", icons::Bell), "Reminders")),
              DialogContent({},
                   DialogHeader({}, DialogTitle({}, "Turn on reminders?"),
                                DialogDescription({},
                                     "You get a note on the morning an item is due.")),
                   DialogFooter({},
                                DialogClose({},
                                     Button({.variant = ButtonVariant::Outline}, "Not now")),
                                DialogClose({}, Button({}, "Turn on")))));
}
```

A dialog in a narrow window, 360 px wide, as on a phone. The box is 32 px
narrower than the window, 328 px, and the header centers the title and the
description.

The footer stacks the buttons in a column, each as wide as the box less its
padding, in the reverse order of the code: Turn on, the last child, on top,
and Not now under it. In a window at least 640 px wide, the header would
start at the left, and the footer would be a row at the right end, with Not
now before Turn on, as in the code. `icon("", icons::Bell)` puts a bell
in front of the trigger's label.

```cpp
template<typename... C> Node* DialogFooter(const DialogFooterProps& p, C&&... children);
```

Builds a box for the buttons at the bottom of a dialog and returns its
node. In a window at least 640 px wide it is a row at the right end, with
8 px between the buttons. In a narrower window it is a column, the last
child on top, and each button is as wide as the box less its padding. Call
it yourself, with its props first and the buttons after them, as
`DialogFooter({}, cancel, save)`. `{.show_close_button = true}` adds
Close after them.

Example: `type_DialogFooterProps.inc`, above.

```cpp
template<typename... C> LibraryNode<detail::AlertDialog> AlertDialog(const AlertDialogProps& p, C&&... children);
```

Builds the root of an alert dialog and returns its node. Like `Dialog`, it
keeps whether the dialog is open, as `p` says, and draws nothing itself, but
the dialog is always modal. Put an `AlertDialogTrigger` and an
`AlertDialogContent` in it, and use the parts with `AlertDialog` in their
names inside it. It keeps its state apart from `Dialog` and `Sheet`, so a
`DialogClose` inside it does not close it.

Example: `type_AlertDialogProps.inc`, above.

```cpp
template<typename... C> LibraryNode<detail::AlertDialogTrigger> AlertDialogTrigger(const DialogTriggerProps& p, C&&... children);
```

Builds the trigger of an alert dialog, as `DialogTrigger` does: its only
child when that is an element, or else a plain button with `p.classes`
around its children. A click opens the dialog, and a screen reader hears
that the trigger opens a dialog.

Example (`AlertDialogTrigger.inc`):

```cpp
#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex items-center gap-2 text-sm",
                txt("text-muted-foreground", "Lost your changes?"),
                AlertDialog({},
                     AlertDialogTrigger({.classes = "rounded-xs font-medium underline underline-offset-4 "
                                                        "focus-visible:ring-2 focus-visible:ring-ring"},
                          "Restore yesterday's copy"),
                     AlertDialogContent({},
                          AlertDialogHeader({},
                                            AlertDialogTitle({},
                                                 "Restore yesterday's copy?"),
                                            AlertDialogDescription({},
                                                 "The list goes back to how it was on June 7, 2026 at 18:00.")),
                          AlertDialogFooter({}, AlertDialogCancel({}, "Cancel"),
                                            AlertDialogAction({}, "Restore")))));
}
```

A trigger made of words in a sentence, not a `Button`. Its child is a
string, so the trigger is a plain button around the words, with the classes
of `DialogTriggerProps`, since a plain button has no look of its own.
`font-medium` makes the words a little bolder, and
`underline underline-offset-4` underlines them, 4 px under the letters.
`focus-visible:ring-2 focus-visible:ring-ring` draws a 2 px ring in the
theme's ring color when the keyboard brings the focus to it, and
`rounded-xs` rounds the corners of the ring by 2 px.

The row around it, `flex items-center gap-2 text-sm`, puts the gray question
and the trigger side by side, 8 px apart, in 14 px letters. The picture
shows the row before a click. A click opens an alert dialog like the one
under `AlertDialogProps`.

```cpp
template<typename... C> LibraryNode<detail::AlertDialogContent> AlertDialogContent(const AlertDialogContentProps& p, C&&... children);
```

Builds the box of an alert dialog and returns its node, as `DialogContent`
does, with these differences:

- The box paints the card surface (`bg-card`, #FFFFFF in light mode and
  #09090B in dark mode), distinct from `DialogContent`'s `bg-background`
  (#FAFAFA in light mode and #09090B in dark mode).
- The box is 512 px wide, or 320 px at `AlertDialogSize::Sm`.
- It has no X.
- A screen reader hears it as an alert dialog, one that needs an answer.
- A press outside the box never closes it, so only its buttons and Escape
  do.
- When it opens, the keyboard focus goes to its `AlertDialogCancel`, or to
  the first button when it has none.

Example: `type_AlertDialogContentProps.inc`, above.

```cpp
template<typename... C> LibraryNode<detail::AlertDialogTitle> AlertDialogTitle(const DialogTextProps& p, C&&... children);
```

Builds the title of an alert dialog: a heading, an `h2` element, in 18 px
semibold letters. A screen reader says it as the name of the dialog. When
the header has an `AlertDialogMedia`, in a box of the default size in a
window at least 640 px wide, the title moves to the right of the media.

Example (`AlertDialogTitle.inc`):

```cpp
#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return AlertDialog({},
              AlertDialogTrigger({},
                   Button({.variant = ButtonVariant::Destructive}, "Delete account")),
              AlertDialogContent({},
                   AlertDialogHeader({},
                                     AlertDialogTitle({.classes = "text-destructive"},
                                          "Delete your account?"),
                                     AlertDialogDescription({},
                                          "Your 14 lists and every note in them are deleted for good.")),
                   AlertDialogFooter({}, AlertDialogCancel({}, "Cancel"),
                                     AlertDialogAction({.variant = ButtonVariant::Destructive},
                                          "Delete account"))));
}
```

An alert dialog for an action that cannot be undone, with its title in red:
`.classes = "text-destructive"` in `DialogTextProps` gives the title the
theme's red, #D51212 in light mode. The trigger and the action are both
`Destructive`, with solid red fills, so the three red elements agree. The
picture shows the dialog open, after a click on Delete account.

```cpp
template<typename... C> LibraryNode<detail::AlertDialogDescription> AlertDialogDescription(const DialogTextProps& p, C&&... children);
```

Builds the description of an alert dialog: a paragraph in 14 px letters, in
the softer color, #64646D in light mode. A screen reader says it after the
name of the dialog.

Example (`AlertDialogDescription.inc`):

```cpp
#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return AlertDialog({},
              AlertDialogTrigger({},
                   Button({.variant = ButtonVariant::Outline}, icon("", icons::Trash2), "Move to trash")),
              AlertDialogContent({},
                   AlertDialogHeader({},
                                     AlertDialogTitle({}, "Move this list to the trash?"),
                                     AlertDialogDescription({},
                                          txt("font-medium text-foreground", "Groceries"),
                                          ", with its 12 items, stays there for 30 days.")),
                   AlertDialogFooter({}, AlertDialogCancel({}, "Cancel"),
                                     AlertDialogAction({}, "Move"))));
}
```

A description that names the list in bolder letters. Its children are a
line of words and a string. `txt("font-medium text-foreground", ...)`
builds the name, Groceries, in medium weight and in the color of text,
darker than the rest. The string follows it on the same line.

Where two pieces of words meet like this, a space at the start or at the
end of a piece is dropped: with the string `" and its 12 items"`, the line
would read Groceriesand its 12 items. So the string here starts with its
comma, and needs no space there. The picture shows the dialog open, after a
click on Move to trash.

```cpp
template<typename... C> Node* AlertDialogHeader(const DialogPartProps& p, C&&... children);
```

Builds a box for the media, the title and the description of an alert
dialog, a grid with 6 px between its rows, and returns its node. In a box of
the default size in a window at least 640 px wide, its words start at the
left, and an `AlertDialogMedia` stands at the left of the title and the
description, 24 px from them. At `Sm`, or in a narrower window, everything
is centered, and the media sits above the title. Pass a `DialogPartProps`
struct before the children: `AlertDialogHeader({}, media, title, description)`.

Example (`AlertDialogHeader.inc`):

```cpp
#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return AlertDialog({},
              AlertDialogTrigger({},
                   Button({.variant = ButtonVariant::Outline}, "Turn off backups")),
              AlertDialogContent({},
                   AlertDialogHeader({},
                                     AlertDialogMedia({}, icon("", icons::TriangleAlert)),
                                     AlertDialogTitle({}, "Turn off backups?"),
                                     AlertDialogDescription({},
                                          "Changes you make from now on are kept only on this device.")),
                   AlertDialogFooter({}, AlertDialogCancel({}, "Keep them on"),
                                     AlertDialogAction({}, "Turn off"))));
}
```

An alert dialog with a warning sign.
`AlertDialogMedia({}, icon("", icons::TriangleAlert))` is the first
child of the header, and holds the icon. The box is of the default size, so
in this window, 640 px wide, the sign stands at the left of the title and
the description. The picture shows the dialog open, after a click on Turn
off backups.

```cpp
template<typename... C> Node* AlertDialogFooter(const DialogPartProps& p, C&&... children);
```

Builds a box for the buttons of an alert dialog and returns its node. In a
window at least 640 px wide, it is a row at the right end, with 8 px
between the buttons. In a narrower window, it is a column, the last child
on top. At `Sm`, it is two columns of the same width, in any window. Pass a
`DialogPartProps` struct before the buttons: `AlertDialogFooter({}, cancel, action)`.

Example (`AlertDialogFooter.inc`):

```cpp
#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return AlertDialog({},
              AlertDialogTrigger({},
                   Button({.variant = ButtonVariant::Outline}, "Close Groceries")),
              AlertDialogContent({},
                   AlertDialogHeader({}, AlertDialogTitle({}, "Save your changes?"),
                                     AlertDialogDescription({},
                                          "You changed 3 items of Groceries since you last saved.")),
                   AlertDialogFooter({},
                                     AlertDialogAction({.variant = ButtonVariant::Ghost,
                                                                 .classes = "sm:me-auto"},
                                          "Don't save"),
                                     AlertDialogCancel({}, "Cancel"),
                                     AlertDialogAction({}, "Save"))));
}
```

An alert dialog with three answers. Don't save is an `AlertDialogAction`
too, so it closes the dialog, with the look of `ButtonVariant::Ghost`.
`.classes = "sm:me-auto"` gives it an automatic margin at its end in a
window at least 640 px wide, which takes the free room of the row: Don't
save goes to the left end, and Cancel and Save stay at the right. In a
narrower window, the column would put Save on top and Don't save at the
bottom. The focus starts on Cancel, the safe answer.

```cpp
template<typename... C> Node* AlertDialogMedia(const DialogPartProps& p, C&&... children);
```

Builds a square for an icon or a small picture at the top or the side of
the header of an alert dialog, and returns its node: 64 px, with sharp
corners (`rounded-none`), on the muted color, #F4F4F5 in light mode. An icon
in it is 32 px, unless it has a size class of its own. Pass `DialogPartProps`
first and make it the first child of `AlertDialogHeader`.

Example (`AlertDialogMedia.inc`):

```cpp
#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return AlertDialog({},
              AlertDialogTrigger({},
                   Button({.variant = ButtonVariant::Ghost}, icon("", icons::LogOut), "Leave list")),
              AlertDialogContent({.size = AlertDialogSize::Sm},
                   AlertDialogHeader({},
                                     AlertDialogMedia({.classes = "bg-destructive/10 text-destructive"},
                                                      icon("", icons::LogOut)),
                                     AlertDialogTitle({}, "Leave Groceries?"),
                                     AlertDialogDescription({},
                                          "You can come back only if someone invites you again.")),
                   AlertDialogFooter({}, AlertDialogCancel({}, "Stay"),
                                     AlertDialogAction({.variant = ButtonVariant::Destructive},
                                          "Leave"))));
}
```

A small alert dialog with a red sign above its title.
`"bg-destructive/10 text-destructive"` makes the icon red, and fills the
square with the theme's red at 10% strength over the box: a pale red in
light mode, and in dark mode, where that red is light and the box dark, a
gray close to the box. At `AlertDialogSize::Sm` the square sits above the
title, in the middle. The trigger is a `Ghost` button with the same icon,
`icons::LogOut`. The picture shows the dialog open, after a click on Leave
list.

```cpp
template<typename... C> LibraryNode<detail::AlertDialogAction> AlertDialogAction(const AlertDialogActionProps& p, C&&... children);
```

Builds the button that confirms, a `Button` with the look of `p` and the
children as its label, and returns its node. A click calls `p.on_click`,
then closes the dialog, unless `on_click` called `e.prevent_default()`. It
does not do the action itself: the deleting, the saving or the signing out
goes in `on_click`.

Example: `type_AlertDialogActionProps.inc`, above.

```cpp
template<typename... C> LibraryNode<detail::AlertDialogCancel> AlertDialogCancel(const AlertDialogCancelProps& p, C&&... children);
```

Builds the button that cancels, a `Button` with a thin border by default and
the children as its label, and returns its node. When the dialog opens, the
keyboard focus goes to it. A click calls `p.on_click`, then closes the
dialog, unless `on_click` called `e.prevent_default()`.

Example: `type_AlertDialogCancelProps.inc`, above.

```cpp
template<typename... C> LibraryNode<detail::Sheet> Sheet(const SheetProps& p, C&&... children);
```

Builds the root of a sheet and returns its node. A sheet is a dialog whose
box is a panel along a side of the window: `Sheet` keeps whether it is open
as `Dialog` does, with the same props, and its parts work the same way. Put
a `SheetTrigger` and a `SheetContent` in it.

Example: `type_SheetProps.inc`, above.

```cpp
template<typename... C> LibraryNode<detail::SheetTrigger> SheetTrigger(const DialogTriggerProps& p, C&&... children);
```

Builds the trigger of a sheet, as `DialogTrigger` does: its only child when
that is an element, or else a plain button with `p.classes` around its
children. A click switches the sheet, and a screen reader hears that the
trigger opens a dialog.

Example (`SheetTrigger.inc`):

```cpp
#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

static Node* place(IconId id, Str label) {
  return SheetClose({},
              Button({.variant = ButtonVariant::Ghost, .classes = "justify-start"},
                     icon("", id), label));
}

Node* example() {
  return Sheet({},
              SheetTrigger({},
                   Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::Icon},
                          icon("", icons::Menu), el(Tag::Span, "sr-only", "Menu"))),
              SheetContent({.side = SideLeft},
                   SheetHeader({}, SheetTitle({}, "Notes"),
                               SheetDescription({}, "Go to a part of the app.")),
                   div("grid gap-1 px-2",
                          place(icons::Inbox, "All notes"),
                          place(icons::Star, "Starred"),
                          place(icons::Trash2, "Trash"))));
}
```

A menu that slides in from the left side of the window, opened by a square
button with three lines on it. `ButtonSize::Icon` makes the trigger a 32 px
square. `el(Tag::Span, "sr-only", "Menu")` builds an element of the tag
you name, here a `span`, with its classes and its children: `sr-only` hides
the word Menu from the screen, and a screen reader says it as the name of
the button.

`.side = SideLeft` puts the panel on the left, 384 px wide in this window.
`place` builds one row of the menu: a `Ghost` button with an icon and a
label, and `justify-start` moves them to its left end. Its parameter of the
type `IconId` is an icon, a number such as `icons::Star`. Each row is in a
`SheetClose`, so a click on it closes the menu. In an app, its `on_click`
would also go to that part. The picture shows the menu open, after a click
on the button, which the panel now covers.

```cpp
template<typename... C> LibraryNode<detail::SheetContent> SheetContent(const SheetContentProps& p, C&&... children);
```

Builds the panel of a sheet and returns its node. While the sheet is
closed, it returns nothing, and stateful child components inside it do not
run. The panel draws in a layer above the page, along the side that
`p.side` names:

- `SideRight` and `SideLeft`: as tall as the window, and 75% as wide as the
  window, but at most 384 px in a window at least 640 px wide.
- `SideTop` and `SideBottom`: as wide as the window, and as tall as the
  children.

It has the page color, a 1 px border along its inner edge, and a shadow.
Its children are stacked with 16 px between them and no space inside its
edges, since the header and the footer bring their own 16 px. It slides in
from its side in 500 ms, and out in 300 ms. The dark layer, the keyboard
focus and what closes the sheet are as in `DialogContent`. A screen reader
hears the panel as a dialog, named by its `SheetTitle`.

Example: `type_SheetContentProps.inc`, above.

```cpp
template<typename... C> LibraryNode<detail::SheetClose> SheetClose(const DialogCloseProps& p, C&&... children);
```

Builds a close part of a sheet, as `DialogClose` does: its only child when
that is an element, or else a plain button with `p.classes` around its
children. A click on it closes the sheet. A `DialogClose` inside the sheet
would close it too.

Example (`SheetClose.inc`):

```cpp
#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Sheet({.modal = false},
              div("flex items-center gap-3",
                     SheetTrigger({},
                          Button({.variant = ButtonVariant::Outline}, icon("", icons::CircleHelp),
                                 "Help")),
                     txt("text-sm text-muted-foreground", "The page stays usable.")),
              SheetContent({.show_close_button = false},
                   SheetHeader({}, SheetTitle({}, "Help"),
                               SheetDescription({}, "Short answers about lists.")),
                   div("grid gap-3 px-4 text-sm",
                          txt("", "Press Ctrl+N for a new note."),
                          txt("", "Drag a note to change its place in the list.")),
                   SheetClose({.classes = "mx-4 self-start rounded-xs text-sm underline "
                                                    "underline-offset-4 focus-visible:ring-2 "
                                                    "focus-visible:ring-ring"},
                        "Hide help")));
}
```

A help panel that leaves the page usable. `SheetProps{.modal = false}`
gives a sheet with no dark layer: a person can go on clicking and typing in
the page, and a click there also closes the sheet. The trigger sits in a
row with a line of words, inside the root. `icons::CircleHelp` is a
question mark in a circle. In the picture, the pointer is still over Help
after its click, and no layer covers it, so the button shows the soft fill
it takes under the pointer.

The panel has no X, as `.show_close_button = false` says. A `SheetClose`
around the words Hide help closes it instead. Its child is a string, so it
is a plain button with classes: `self-start` keeps it as wide as its words,
at the start of the column, and `mx-4` lines it up with the title, 16 px
from the edge. `underline` and the ring classes work as in the example under
`AlertDialogTrigger`.

```cpp
template<typename... C> LibraryNode<detail::SheetTitle> SheetTitle(const DialogTextProps& p, C&&... children);
```

Builds the title of a sheet: a heading, an `h2` element, in semibold
letters of the page's normal size, 16 px, in the color of text. A screen
reader says it as the name of the panel.

Example (`SheetTitle.inc`):

```cpp
#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  StateHandle<int> unread = use_state(3);
  return Sheet({},
              SheetTrigger({},
                   Button({.variant = ButtonVariant::Outline}, "Notifications")),
              SheetContent({},
                   div("flex items-center justify-between ps-4 pe-12 pt-4",
                          SheetTitle({.classes = "text-lg"}, "Notifications"),
                          Button({.variant = ButtonVariant::Link,
                                  .size = ButtonSize::Sm,
                                  .disabled = unread.get() == 0,
                                  .on_click = [unread] { unread.set(0); }},
                                 "Mark all read")),
                   txt("px-4 text-sm text-muted-foreground", fmt("Unread: %d", unread.get()))));
}
```

A panel of notifications with a button beside its title. A `SheetTitle`
does not need a `SheetHeader`: here it sits in a row of its own,
`flex items-center justify-between`, with Mark all read at the other end.
`pe-12` keeps 48 px free at the end of the row for the X, and `ps-4 pt-4`
gives 16 px at the start and the top, as a header would.
`.classes = "text-lg"` makes the title 18 px.

`ButtonVariant::Link` makes Mark all read look like a link, and
`ButtonSize::Sm` selects the 28 px compact preset (`h-7 text-xs`, with `Link`
overriding padding and height to `p-0! h-auto!`). Its `on_click`,
`[unread] { unread.set(0); }`, sets the count to 0. Then the button takes
the muted colors and loses its underline, since
`.disabled = unread.get() == 0`, and the line reads Unread: 0.

```cpp
template<typename... C> LibraryNode<detail::SheetDescription> SheetDescription(const DialogTextProps& p, C&&... children);
```

Builds the description of a sheet: a paragraph in 14 px letters, in the
softer color, #64646D in light mode. A screen reader says it after the name
of the panel.

Example (`SheetDescription.inc`):

```cpp
#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Sheet({},
              SheetTrigger({},
                   Button({.variant = ButtonVariant::Outline}, icon("", icons::RefreshCw), "Sync")),
              SheetContent({.side = SideBottom},
                   SheetHeader({}, SheetTitle({}, "Sync"),
                               SheetDescription({},
                                    "Last synced on June 8, 2026 at 9:41. A note you change here reaches "
                                    "your other devices the next time both are online, so nothing is lost "
                                    "while one of them is off.")),
                   SheetFooter({.classes = "items-start"},
                               SheetClose({}, Button({}, "Sync now")))));
}
```

A sheet along the bottom of the window, with a long description. In a panel
as wide as the window, the description wraps 16 px from the right edge,
like any paragraph. `SheetFooter({.classes = "items-start"}, ...)` keeps
Sync now as wide as its label, at the start of the footer, instead of as wide
as the panel. `icons::RefreshCw` is two arrows that go round.

```cpp
template<typename... C> Node* SheetHeader(const DialogPartProps& p, C&&... children);
```

Builds a box for the title and the description of a sheet, a column with
6 px between them and 16 px of space inside its edges, and returns its
node. Its words start at the left. Pass `DialogPartProps` first:
`SheetHeader({}, title, description)`.

Example (`SheetHeader.inc`):

```cpp
#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Sheet({},
              SheetTrigger({},
                   Button({.variant = ButtonVariant::Secondary}, "Check for updates")),
              SheetContent({.side = SideTop, .show_close_button = false},
                   SheetHeader({.classes = "items-center text-center"},
                               SheetTitle({}, "Version 2.4 is ready"),
                               SheetDescription({},
                                    "Restart the app to use it. Your notes stay as they are.")),
                   div("flex justify-center gap-2 pb-4",
                          SheetClose({},
                               Button({.variant = ButtonVariant::Outline}, "Later")),
                          SheetClose({}, Button({}, "Restart now")))));
}
```

A sheet along the top of the window that says an update is ready.
`.side = SideTop` puts the panel along the top, and
`{.classes = "items-center text-center"}` centers the title and the
description in the header. The row under it, `flex justify-center gap-2 pb-4`,
puts Later and Restart now side by side in the middle, 8 px apart, and each is
in a `SheetClose`. `ButtonVariant::Secondary` gives the trigger, Check for
updates, a soft fill. In the picture, the panel covers it.

```cpp
template<typename... C> Node* SheetFooter(const DialogPartProps& p, C&&... children);
```

Builds a box for the buttons at the bottom of a sheet and returns its node:
a column with 8 px between the buttons and 16 px of space inside its edges,
each button as wide as the panel less that space. `mt-auto` gives it the
free room above it, so it sits at the bottom of a panel on the right or the
left. Pass `DialogPartProps` first:
`SheetFooter({}, buttons...)`.

Example (`SheetFooter.inc`):

```cpp
#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

static Node* line(Str item, Str price) {
  return div("flex justify-between", txt("", item), txt("", price));
}

Node* example() {
  return Sheet({},
              SheetTrigger({},
                   Button({.variant = ButtonVariant::Outline}, "Cart (2)")),
              SheetContent({},
                   SheetHeader({}, SheetTitle({}, "Cart"),
                               SheetDescription({}, "2 items, ready to order.")),
                   div("grid gap-2 px-4 text-sm", line("Notebook", "$12"), line("Pen, blue", "$3")),
                   SheetFooter({}, Button({}, "Check out, $15"),
                               SheetClose({},
                                    Button({.variant = ButtonVariant::Outline}, "Keep shopping")))));
}
```

A cart in a panel on the right, opened by the button Cart (2), with two
buttons at its bottom. `line` builds one row of the cart: the item at the
left and its price at the right. The footer holds Check out, $15, in the
main color, which does nothing in this example, and Keep shopping, with a
thin border, which a `SheetClose` makes close the sheet. Both are as wide as
the panel, less 16 px on each side.
